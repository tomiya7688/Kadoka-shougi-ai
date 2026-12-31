#include "kadoka/diffusearch/denoise.hpp"

#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace kadoka::shogi::diffusearch {

namespace {

/*
{
  "責務": { "next_random": "64bit の状態から再現できる擬似乱数（splitmix64）を 1 つ進めて返す" },
  "引数": { "state": "更新される状態" },
  "戻り値": { "value": "乱数値" }
}
*/
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "uniform01": "[0,1) の一様乱数を返す" },
  "引数": { "state": "更新される状態" },
  "戻り値": { "value": "[0,1) の値" }
}
*/
double uniform01(std::uint64_t& state) {
    return static_cast<double>(next_random(state) >> 11) / 9007199254740992.0;
}

/*
{
  "責務": { "index_of_token": "許容一覧の中のトークンの位置を返す" },
  "引数": { "allowed": "許容一覧", "token": "トークン" },
  "戻り値": { "index": "位置。無ければ allowed.size()" }
}
*/
std::size_t index_of_token(std::span<const Token> allowed, Token token) {
    return static_cast<std::size_t>(std::find(allowed.begin(), allowed.end(), token) - allowed.begin());
}

/*
{
  "責務": { "root_distribution": "現在手スロット 3 つの分布から、各合法手の確率（正規化済み）を作る" },
  "引数": { "model": "モデル", "cache": "順伝播の結果", "legal": "合法手", "tokens": "合法手ごとの 3 トークン" },
  "戻り値": { "probs": "合法手ごとの確率。合計 1（全て 0 なら一様）" }
}
*/
std::vector<double> root_distribution(const DiffusionModel& model, const ForwardCache& cache,
                                      const std::vector<std::array<Token, kMoveTokens>>& tokens) {
    std::vector<float> src;
    std::vector<float> to;
    std::vector<float> promote;
    model.slot_probabilities(cache, 0, src);
    model.slot_probabilities(cache, 1, to);
    model.slot_probabilities(cache, 2, promote);
    const std::span<const Token> src_allowed = allowed_tokens(TokenKind::Src);
    const std::span<const Token> to_allowed = allowed_tokens(TokenKind::To);
    const std::span<const Token> promote_allowed = allowed_tokens(TokenKind::Promote);
    std::vector<double> probs(tokens.size(), 0.0);
    double total = 0.0;
    for (std::size_t index = 0; index < tokens.size(); ++index) {
        probs[index] = static_cast<double>(src[index_of_token(src_allowed, tokens[index][0])]) *
                       static_cast<double>(to[index_of_token(to_allowed, tokens[index][1])]) *
                       static_cast<double>(promote[index_of_token(promote_allowed, tokens[index][2])]);
        total += probs[index];
    }
    for (double& value : probs) {
        value = total > 0.0 ? value / total : 1.0 / static_cast<double>(probs.size());
    }
    return probs;
}

/*
{
  "責務": { "argmax_first": "最大値の最初の添字を返す（同点は先頭）" },
  "引数": { "values": "値" },
  "戻り値": { "index": "添字" }
}
*/
std::size_t argmax_first(const std::vector<double>& values) {
    std::size_t best = 0;
    for (std::size_t index = 1; index < values.size(); ++index) {
        if (values[index] > values[best]) {
            best = index;
        }
    }
    return best;
}

/*
{
  "責務": { "entropy_of": "確率分布のエントロピー（nat）を返す" },
  "引数": { "values": "確率" },
  "戻り値": { "entropy": "エントロピー" }
}
*/
double entropy_of(const std::vector<double>& values) {
    double entropy = 0.0;
    for (const double value : values) {
        if (value > 0.0) {
            entropy -= value * std::log(value);
        }
    }
    return entropy;
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを返す" },
  "引数": { "started": "開始時刻", "limit": "時間上限（無ければ無制限）" },
  "戻り値": { "over": "超えていれば true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point started,
                  const std::optional<std::chrono::milliseconds>& limit) {
    return limit && std::chrono::steady_clock::now() - started >= *limit;
}

/*
{
  "責務": { "recover_history": "連続する局面の組から、直近に指された着手を復元して履歴トークンにする" },
  "引数": { "history": "根までの局面履歴（末尾は根）", "max_moves": "復元する最大手数" },
  "戻り値": { "tokens": "新しい順の履歴トークン。着手で繋がらない所で打ち切る" }
}
*/
std::vector<Token> recover_history(std::span<const Position> history, std::size_t max_moves) {
    std::vector<Token> tokens;
    for (std::size_t index = history.size(); index > 1 && tokens.size() < max_moves * kMoveTokens; --index) {
        const Position& before = history[index - 2];
        const std::vector<Move> legal = generate_legal_moves(before);
        const auto found = std::find_if(legal.begin(), legal.end(), [&](const Move& move) {
            return detail::same_position(before.after_move(move), history[index - 1]);
        });
        if (found == legal.end()) {
            break;
        }
        const std::array<Token, kMoveTokens> move_tokens = encode_move(*found);
        tokens.insert(tokens.end(), move_tokens.begin(), move_tokens.end());
    }
    return tokens;
}

/*
{
  "責務": { "constrain_future": "現在手を仮定して、未来の着手を手順の順に Core の合法手だけから確定する（制約付き denoise、#444）" },
  "処理": [
    "現在手の後の局面から、各手で 3 スロットの確率の積が最大（sample が 1 以上なら確率に比例して抽選）の合法手を選ぶ",
    "盤面スロットには Core の再生結果を書き、終局・千日手なら TERM・PAD にする"
  ],
  "引数": { "model": "モデル", "cache": "直近の順伝播", "history": "根までの履歴", "root_move": "仮定する現在手（#444）", "plies": "確定する未来の手数", "sample": "sample 番号", "rng": "乱数状態", "tokens": "未来系列（現在手スロットは変えない）" },
  "戻り値": { "committed": "確定したスロット数" },
  "副作用": { "tokens": "現在手以外のスロットを作り直す" }
}
*/
std::size_t constrain_future(const DiffusionModel& model, const ForwardCache& cache, std::span<const Position> history,
                             const Move& root_move, std::size_t plies, std::uint32_t sample, std::uint64_t& rng,
                             std::vector<Token>& tokens) {
    const FutureLayout layout = model.config().layout;
    std::fill(tokens.begin() + static_cast<std::ptrdiff_t>(kMoveTokens), tokens.end(), kMaskToken);
    std::vector<Position> path(history.begin(), history.end());
    path.push_back(path.back().after_move(root_move));
    std::size_t committed = 0;
    const bool has_state = layout.variant != SequenceVariant::ActionOnly;
    const auto write_state = [&](std::size_t ply) {
        if (has_state && ply < layout.horizon) {
            const std::array<Token, kStateTokens> state = encode_state(path.back());
            std::copy(state.begin(), state.end(),
                      tokens.begin() + static_cast<std::ptrdiff_t>(layout.state_offset(ply)));
            committed += kStateTokens;
        }
    };
    write_state(1);
    std::vector<float> probs[kMoveTokens];
    for (std::size_t ply = 1; ply < layout.horizon && ply <= plies; ++ply) {
        if (adjudicate_terminal_position(path.back()).status != TerminalPositionStatus::Ongoing ||
            adjudicate_repetition(path).status != RepetitionStatus::None) {
            // 終局後は最初の着手を TERM、以降を PAD にする
            for (std::size_t rest = ply; rest < layout.horizon; ++rest) {
                const Token fill = rest == ply ? kTermToken : kPadToken;
                std::fill_n(tokens.begin() + static_cast<std::ptrdiff_t>(layout.action_offset(rest)), kMoveTokens,
                            fill);
                committed += kMoveTokens;
                if (has_state && rest + 1 < layout.horizon) {
                    std::fill_n(tokens.begin() + static_cast<std::ptrdiff_t>(layout.state_offset(rest + 1)),
                                kStateTokens, fill);
                    committed += kStateTokens;
                }
            }
            break;
        }
        const std::vector<Move> legal = generate_legal_moves(path.back());
        const std::size_t action = layout.action_offset(ply);
        for (std::size_t part = 0; part < kMoveTokens; ++part) {
            model.slot_probabilities(cache, action + part, probs[part]);
        }
        std::vector<double> scores;
        double total = 0.0;
        for (const Move& move : legal) {
            const std::array<Token, kMoveTokens> move_tokens = encode_move(move);
            double score = 1.0;
            for (std::size_t part = 0; part < kMoveTokens; ++part) {
                const std::span<const Token> allowed = allowed_tokens(layout.slot_kind(action + part));
                score *= static_cast<double>(probs[part][index_of_token(allowed, move_tokens[part])]);
            }
            scores.push_back(score);
            total += score;
        }
        std::size_t pick = argmax_first(scores);
        if (sample > 0) {
            double draw = uniform01(rng) * total;
            for (std::size_t k = 0; k < scores.size(); ++k) {
                draw -= scores[k];
                if (draw < 0.0) {
                    pick = k;
                    break;
                }
            }
        }
        const std::array<Token, kMoveTokens> chosen = encode_move(legal[pick]);
        std::copy(chosen.begin(), chosen.end(), tokens.begin() + static_cast<std::ptrdiff_t>(action));
        committed += kMoveTokens;
        path.push_back(path.back().after_move(legal[pick]));
        write_state(ply + 1);
    }
    if (layout.has_value_slot() && plies + 1 >= layout.horizon) {
        model.slot_probabilities(cache, tokens.size() - 1, probs[0]);
        const std::size_t best =
            static_cast<std::size_t>(std::max_element(probs[0].begin(), probs[0].end()) - probs[0].begin());
        tokens.back() = allowed_tokens(TokenKind::Value)[best];
        ++committed;
    }
    return committed;
}

} // namespace

/*
{
  "責務": { "run_denoise": "現在局面を条件に、MASK だけの未来から反復 denoise して現在手の分布を作る" },
  "引数": { "model": "モデル", "position": "根局面", "history": "履歴", "limits": "上限", "config": "設定", "cancel": "中断旗" },
  "戻り値": { "outcome": "推論結果" },
  "エラー": { "std::invalid_argument": "履歴が空・末尾が不一致、passes または samples が 0" }
}
*/
DenoiseOutcome run_denoise(const DiffusionModel& model, const Position& position, std::span<const Position> history,
                           const SearchLimits& limits, const InferenceConfig& config, const std::atomic<bool>& cancel,
                           std::span<const Token> past_moves) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (config.passes == 0 || config.samples == 0) {
        throw std::invalid_argument("diffusearch passes and samples must be at least 1");
    }
    DenoiseOutcome outcome;
    const auto started = std::chrono::steady_clock::now();
    if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        return outcome;
    }
    outcome.legal_moves = generate_legal_moves(position);
    if (outcome.legal_moves.empty()) {
        outcome.stop = "no_legal_moves";
        return outcome;
    }
    const FutureLayout layout = model.config().layout;
    const std::size_t slots = layout.slot_count();
    const std::size_t root_slots = kMoveTokens;
    const std::size_t future_slots = slots - root_slots;
    const std::array<Token, kStateTokens> state = encode_state(position);
    std::vector<Token> root(state.begin(), state.end());
    const std::size_t history_moves = model.config().history_moves;
    if (history_moves > 0) {
        const std::vector<Token> past = past_moves.empty() ? recover_history(history, history_moves)
                                                           : std::vector<Token>(past_moves.begin(), past_moves.end());
        root.insert(root.end(), past.begin(), past.end());
        root.resize(kStateTokens + history_moves * kMoveTokens, kPadToken);
    }
    std::vector<std::array<Token, kMoveTokens>> move_tokens;
    for (const Move& move : outcome.legal_moves) {
        move_tokens.push_back(encode_move(move));
    }
    // 開始時点で合法な fallback を確保する。順伝播が 1 回も完了しなくても先頭の合法手を返す
    outcome.root_probs.assign(outcome.legal_moves.size(), 1.0 / static_cast<double>(outcome.legal_moves.size()));
    outcome.best_index = 0;

    const std::uint64_t pass_budget = limits.node_limit.value_or(std::numeric_limits<std::uint64_t>::max());
    std::vector<double> accumulated(outcome.legal_moves.size(), 0.0);
    double accumulated_weight = 0.0;
    std::uint32_t finished_samples = 0;
    bool have_current = false;
    std::vector<double> current;
    ForwardCache cache;
    std::vector<float> probs;
    outcome.stop = "completed";
    bool stopped = false;
    std::size_t previous_best = 0;

    for (std::uint32_t sample = 0; sample < config.samples && !stopped; ++sample) {
        std::vector<Token> tokens(slots, kMaskToken);
        std::vector<std::uint8_t> committed(slots, 0);
        std::size_t committed_count = 0;
        std::uint64_t rng = config.seed ^ ((static_cast<std::uint64_t>(sample) + 1) * 0xD6E8FEB86659FD93ULL);
        bool sample_complete = true;
        for (std::uint32_t pass = 0; pass < config.passes; ++pass) {
            // 各順伝播の前に中断旗・時間上限・回数の上限を確かめる。完了済みの結果は保持する
            if (cancel.load(std::memory_order_relaxed)) {
                outcome.stop = "cancel";
            } else if (elapsed_over(started, limits.time_limit)) {
                outcome.stop = "time_limit";
            } else if (outcome.passes_done >= pass_budget) {
                outcome.stop = "node_limit";
            }
            if (outcome.stop != "completed") {
                stopped = true;
                sample_complete = false;
                break;
            }
            std::vector<Token> input = tokens;
            if (config.ablation == FutureAblation::BlockFuture) {
                std::fill(input.begin() + static_cast<std::ptrdiff_t>(root_slots), input.end(), kMaskToken);
            } else if (config.ablation == FutureAblation::ShuffleFuture) {
                // 復元済みトークンを、同じ種類のスロットの間でシャッフルして見せる
                for (std::size_t kind = 0; kind < 7; ++kind) {
                    std::vector<std::size_t> same;
                    for (std::size_t slot = root_slots; slot < slots; ++slot) {
                        if (committed[slot] != 0 && static_cast<std::size_t>(layout.slot_kind(slot)) == kind) {
                            same.push_back(slot);
                        }
                    }
                    for (std::size_t i = same.size(); i > 1; --i) {
                        std::swap(input[same[i - 1]], input[same[static_cast<std::size_t>(next_random(rng) % i)]]);
                    }
                }
            }
            model.forward(root, input, cache);
            current = root_distribution(model, cache, move_tokens);
            have_current = true;
            ++outcome.passes_done;
            PassTrace trace;
            trace.sample = sample;
            trace.pass = pass;
            trace.committed = committed_count;
            trace.root_entropy = entropy_of(current);
            trace.best_index = argmax_first(current);
            trace.best_changed = outcome.trace.size() > 0 && trace.best_index != previous_best;
            previous_best = trace.best_index;
            outcome.trace.push_back(trace);

            // 最後の順伝播以外では、確信度の高い未来トークンを段階的に確定する（現在手スロットは確定しない）
            if (pass + 1 < config.passes && config.consistency == ConsistencyMode::ConstrainedDenoise) {
                // 現在の最有力手を仮定して、未来を手順の順に合法手だけで作り直す（#444）
                const std::size_t plies =
                    ((layout.horizon - 1U) * (pass + 1U) + (config.passes - 2U)) / (config.passes - 1U);
                committed_count = constrain_future(model, cache, history, outcome.legal_moves[argmax_first(current)],
                                                   plies, sample, rng, tokens);
                for (std::size_t slot = root_slots; slot < slots; ++slot) {
                    committed[slot] = tokens[slot] != kMaskToken ? 1 : 0;
                }
            } else if (pass + 1 < config.passes) {
                const std::size_t target = (future_slots * (pass + 1U) + (config.passes - 2U)) / (config.passes - 1U);
                struct Candidate {
                    std::size_t slot;
                    Token token;
                    float confidence;
                };
                std::vector<Candidate> candidates;
                for (std::size_t slot = root_slots; slot < slots; ++slot) {
                    if (committed[slot] != 0) {
                        continue;
                    }
                    const std::span<const Token> allowed = allowed_tokens(layout.slot_kind(slot));
                    model.slot_probabilities(cache, slot, probs);
                    std::size_t pick =
                        static_cast<std::size_t>(std::max_element(probs.begin(), probs.end()) - probs.begin());
                    if (sample > 0) {
                        // 2 番目以降の sample は分布からサンプルして、多様な未来を作る
                        double draw = uniform01(rng);
                        for (std::size_t k = 0; k < probs.size(); ++k) {
                            draw -= static_cast<double>(probs[k]);
                            if (draw < 0.0) {
                                pick = k;
                                break;
                            }
                        }
                    }
                    candidates.push_back({slot, allowed[pick], probs[pick]});
                }
                std::stable_sort(candidates.begin(), candidates.end(),
                                 [](const Candidate& a, const Candidate& b) { return a.confidence > b.confidence; });
                for (const Candidate& candidate : candidates) {
                    if (committed_count >= target) {
                        break;
                    }
                    tokens[candidate.slot] = candidate.token;
                    committed[candidate.slot] = 1;
                    ++committed_count;
                }
                if (config.consistency == ConsistencyMode::ReplayRepair) {
                    std::vector<Token> probe = tokens;
                    const auto& assumed = move_tokens[argmax_first(current)];
                    std::copy(assumed.begin(), assumed.end(), probe.begin());
                    const FutureReplay replay = replay_future(position, history, probe, layout);
                    // MASK が残るだけの未完了（Malformed）は戻さず、不合法な手以降だけを MASK へ戻す
                    if (replay.failure != ReplayFailure::None && replay.failure != ReplayFailure::Malformed) {
                        for (std::size_t slot = std::max(root_slots, layout.action_offset(replay.failure_ply));
                             slot < slots; ++slot) {
                            if (committed[slot] != 0) {
                                tokens[slot] = kMaskToken;
                                committed[slot] = 0;
                                --committed_count;
                            }
                        }
                    }
                }
            }
        }
        if (sample_complete) {
            ++finished_samples;
            const std::size_t chosen = argmax_first(current);
            std::copy(move_tokens[chosen].begin(), move_tokens[chosen].end(), tokens.begin());
            if (config.consistency == ConsistencyMode::ConstrainedDenoise) {
                constrain_future(model, cache, history, outcome.legal_moves[chosen], layout.horizon, sample, rng,
                                 tokens);
            }
            FutureReplay replay = replay_future(position, history, tokens, layout);
            if (config.consistency == ConsistencyMode::ReplayRepair && replay.failure != ReplayFailure::None) {
                // 不整合以降を TERM・PAD へ置き換える（対局終了の主張ではなく、仮説の打ち切り、#444）
                const std::size_t cut = layout.action_offset(replay.failure_ply);
                std::fill(tokens.begin() + static_cast<std::ptrdiff_t>(cut), tokens.end(), kPadToken);
                std::fill_n(tokens.begin() + static_cast<std::ptrdiff_t>(cut), kMoveTokens, kTermToken);
                if (layout.has_value_slot()) {
                    tokens.back() = quantize_value(0);
                }
                replay = replay_future(position, history, tokens, layout);
            }
            double weight = 1.0;
            if (config.consistency == ConsistencyMode::Rerank && replay.failure != ReplayFailure::None) {
                weight = (1.0 + static_cast<double>(replay.legal_prefix)) / (1.0 + static_cast<double>(layout.horizon));
            }
            accumulated_weight += weight;
            for (std::size_t index = 0; index < current.size(); ++index) {
                accumulated[index] += weight * current[index];
            }
            if (sample == 0) {
                // sample 0 の復元した未来と再生診断を返す。現在手スロットは選んだ手で埋める
                outcome.future = tokens;
                outcome.replay = std::move(replay);
                outcome.replay_valid = true;
                if (layout.has_value_slot()) {
                    outcome.value_cp = dequantize_value(tokens.back());
                }
            }
        }
    }
    outcome.samples_done = finished_samples;
    // 完了した sample があればその平均、無ければ最新の順伝播の分布を使う
    if (finished_samples > 0) {
        for (std::size_t index = 0; index < accumulated.size(); ++index) {
            outcome.root_probs[index] = accumulated[index] / accumulated_weight;
        }
        outcome.best_index = argmax_first(outcome.root_probs);
    } else if (have_current) {
        outcome.root_probs = current;
        outcome.best_index = argmax_first(current);
    }
    return outcome;
}

/*
{
  "責務": { "evaluate_records": "系列の現在局面で推論し、現在手の精度・未来の再生整合・遅延を集計する" },
  "引数": { "model": "モデル", "records": "系列", "indices": "評価する添字", "config": "推論の設定" },
  "戻り値": { "metrics": "集計" },
  "エラー": { "std::invalid_argument": "系列がモデルの配置と合わない" }
}
*/
EvalMetrics evaluate_records(const DiffusionModel& model, std::span<const SequenceRecord> records,
                             std::span<const std::size_t> indices, const InferenceConfig& config) {
    EvalMetrics metrics;
    std::vector<double> latencies;
    const std::atomic<bool> never{false};
    double prefix_sum = 0.0;
    double entropy_sum = 0.0;
    std::size_t replay_count = 0;
    std::size_t replay_ok = 0;
    std::size_t compared = 0;
    std::size_t mismatch = 0;
    std::size_t top1 = 0;
    std::size_t legal = 0;
    const FutureLayout layout = model.config().layout;
    for (const std::size_t index : indices) {
        if (index >= records.size() || records[index].future.size() != layout.slot_count()) {
            throw std::invalid_argument("diffusearch record does not match the model layout");
        }
        const SequenceRecord& record = records[index];
        const Position position = decode_state(record.root);
        const Position single[1] = {position};
        const auto begin = std::chrono::steady_clock::now();
        const DenoiseOutcome outcome = run_denoise(model, position, std::span<const Position>(single, 1),
                                                   SearchLimits{}, config, never, record.history);
        const auto end = std::chrono::steady_clock::now();
        if (outcome.legal_moves.empty()) {
            continue;
        }
        latencies.push_back(std::chrono::duration<double, std::micro>(end - begin).count());
        ++metrics.samples;
        const Move& chosen = outcome.legal_moves[outcome.best_index];
        const std::array<Token, kMoveTokens> chosen_tokens = encode_move(chosen);
        const std::array<Token, kMoveTokens> truth_tokens = encode_move(record.root_move);
        if (chosen_tokens == truth_tokens) {
            ++top1;
        }
        ++legal;
        entropy_sum += entropy_of(outcome.root_probs);
        if (outcome.replay_valid) {
            ++replay_count;
            prefix_sum += static_cast<double>(outcome.replay.legal_prefix) / static_cast<double>(layout.horizon);
            if (outcome.replay.failure == ReplayFailure::None) {
                ++replay_ok;
            }
            compared += outcome.replay.state_compared;
            mismatch += outcome.replay.state_mismatch;
        }
    }
    if (metrics.samples == 0) {
        return metrics;
    }
    const double count = static_cast<double>(metrics.samples);
    metrics.root_top1 = static_cast<double>(top1) / count;
    metrics.legal_rate = static_cast<double>(legal) / count;
    metrics.mean_entropy = entropy_sum / count;
    if (replay_count > 0) {
        metrics.mean_legal_prefix_ratio = prefix_sum / static_cast<double>(replay_count);
        metrics.full_replay_rate = static_cast<double>(replay_ok) / static_cast<double>(replay_count);
    }
    metrics.state_mismatch_rate = compared > 0 ? static_cast<double>(mismatch) / static_cast<double>(compared) : 0.0;
    std::sort(latencies.begin(), latencies.end());
    const std::size_t p95 =
        std::min(latencies.size() - 1, static_cast<std::size_t>(std::ceil(0.95 * latencies.size())) - 1);
    metrics.p95_latency_us = latencies[p95];
    return metrics;
}

} // namespace kadoka::shogi::diffusearch
