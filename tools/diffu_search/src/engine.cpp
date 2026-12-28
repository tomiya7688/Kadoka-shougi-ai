#include "kadoka/diffu_search/engine.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace kadoka::diffu_search {
namespace {

using shogi::Move;
using shogi::Position;

/*
{ "責務": { "move_distribution": "from・to・promote の予測を合法手上の分布にする（現在手の合法 mask）" },
  "処理": ["合法手ごとに3つの確率の積を取り、合法手内で正規化する"],
  "引数": { "model": "モデル", "predicted": "未来の予測分布", "moves": "合法手" },
  "戻り値": { "probability": "合法手順の分布" } }
*/
std::vector<double> move_distribution(const Denoiser& model, const std::vector<std::vector<double>>& predicted,
                                      const std::vector<Move>& moves) {
    std::array<std::vector<int>, 3> ranges{model.future_range(0), model.future_range(1), model.future_range(2)};
    std::vector<double> score;
    double total = 0.0;
    for (const Move& move : moves) {
        const auto action = encode_action(move);
        double value = 1.0;
        for (std::size_t i = 0; i < 3; ++i) {
            value *= predicted[i][static_cast<std::size_t>(action[i] - ranges[i].front())];
        }
        score.push_back(value);
        total += value;
    }
    for (double& value : score)
        value = total > 0.0 ? value / total : 1.0 / static_cast<double>(score.size());
    return score;
}

/*
{ "責務": { "repair_states": "生成した a_i を再生し、状態tokenを再生盤面に置き換える（拡張: replay 補正）" },
  "処理": ["先頭から着手を再生する", "不合法になった以降はそのまま残す"],
  "引数": { "spec": "系列の設定", "root": "現局面", "future": "置き換える未来token" }, "戻り値": [] }
*/
void repair_states(const SequenceSpec& spec, const Position& root, std::vector<int>& future) {
    if (spec.layout == Layout::action_only)
        return;
    Position current = root;
    std::size_t cursor = 0;
    for (int ply = 0; ply < spec.horizon; ++ply) {
        if (ply > 0) {
            const auto state = encode_state(current);
            std::copy(state.begin(), state.end(), future.begin() + static_cast<std::ptrdiff_t>(cursor));
            cursor += kStateTokens;
        }
        const auto move = decode_action(future[cursor], future[cursor + 1], future[cursor + 2]);
        cursor += kActionTokens + (spec.layout == Layout::state_action_value ? 1U : 0U);
        const auto legal = shogi::generate_legal_moves(current);
        if (!move || std::none_of(legal.begin(), legal.end(), [&](const Move& candidate) {
                return encode_action(candidate) == encode_action(*move);
            })) {
            return;
        }
        current = current.after_move(*move);
    }
}

} // namespace

DiffuSearchEngine::DiffuSearchEngine(Denoiser model, const InferenceConfig& config)
    : model_(std::move(model)), config_(config) {
    if (config.steps < 1 || config.samples < 1) {
        throw std::invalid_argument("diffu_search: steps と samples は1以上です");
    }
}

shogi::SearchResult DiffuSearchEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    const shogi::SearchHistoryView history{std::span<const Position>(&position, 1)};
    return search(shogi::SearchRequest{position, limits, history});
}

shogi::SearchResult DiffuSearchEngine::search(const shogi::SearchRequest& request) {
    const auto start = std::chrono::steady_clock::now();
    const auto history = request.history.positions;
    if (history.empty() || !shogi::detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("diffu_search: 履歴の末尾が探索局面と一致しません");
    }
    trace_ = Trace{};
    shogi::SearchResult result;
    const auto moves = shogi::generate_legal_moves(request.position);
    if (moves.empty() || is_terminal(history)) {
        trace_.stop = StopReason::terminal;
        result.action = shogi::EngineAction::Resign;
        result.info = "terminal";
        return result;
    }

    const SequenceSpec& spec = model_.config().spec;
    const Schedule& schedule = model_.schedule();
    const std::vector<int> condition = build_condition(spec, history);
    const std::size_t size = model_.future_size();
    const bool one_step = model_.config().one_step;
    const int steps = one_step ? 1 : std::min(config_.steps, schedule.steps());
    const int samples = one_step ? 1 : config_.samples;
    std::mt19937_64 rng(config_.seed);
    std::vector<double> accumulated(moves.size(), 0.0);
    double total_weight = 0.0;
    std::set<std::array<int, 3>> replies;
    std::chrono::steady_clock::duration longest{0};

    // 呼出しの前に予算を確かめる。直前までの最長の呼出し時間も見込む。
    const auto exhausted = [&] {
        if (cancel_ && cancel_->load()) {
            trace_.stop = StopReason::cancelled;
        } else if (request.limits.node_limit && trace_.forward_passes >= *request.limits.node_limit) {
            trace_.stop = StopReason::node_limit;
        } else if (request.limits.time_limit &&
                   std::chrono::steady_clock::now() - start + longest >= *request.limits.time_limit) {
            trace_.stop = StopReason::time_limit;
        } else {
            return false;
        }
        return true;
    };

    for (int sample = 0; sample < samples && trace_.stop == StopReason::completed; ++sample) {
        std::vector<int> future(size, kMask);
        if (!one_step) {
            for (std::size_t i = 0; i < size; ++i) {
                const auto range = model_.future_range(i);
                future[i] = range[rng() % range.size()];
            }
        }
        std::vector<double> root;
        int done = 0;
        for (; done < steps && !exhausted(); ++done) {
            const int t = schedule.steps() * (steps - done) / steps;
            const int next = schedule.steps() * (steps - done - 1) / steps;
            if (config_.future != FutureInfo::normal && !one_step) {
                for (std::size_t i = kActionTokens; i < size; ++i) {
                    const auto range = model_.future_range(i);
                    future[i] = config_.future == FutureInfo::blocked ? kMask : range[rng() % range.size()];
                }
            }
            const auto before = std::chrono::steady_clock::now();
            const auto predicted = model_.predict(condition, future, t);
            longest = std::max(longest, std::chrono::steady_clock::now() - before);
            ++trace_.forward_passes;
            ++trace_.steps_completed;
            root = move_distribution(model_, predicted, moves);
            if (one_step)
                continue;
            for (std::size_t i = 0; i < size; ++i) {
                const auto range = model_.future_range(i);
                const auto found = std::find(range.begin(), range.end(), future[i]);
                // MASK（blocked）は一様雑音として扱う。
                const int current = found == range.end() ? static_cast<int>(rng() % range.size())
                                                         : static_cast<int>(found - range.begin());
                const auto p = schedule.reverse(current, predicted[i], t, next);
                future[i] = range[static_cast<std::size_t>(sample_index(p, rng))];
            }
            if (config_.correction == Correction::replay)
                repair_states(spec, request.position, future);
        }
        if (root.empty())
            break;

        double weight = 1.0;
        if (done == steps) {
            ++trace_.samples_completed;
            if (!one_step) {
                const ReplayResult replay = replay_future(spec, history, future);
                trace_.legal_prefix.push_back(replay.legal_prefix);
                trace_.first_illegal.push_back(replay.first_illegal);
                trace_.state_tokens_checked += replay.state_tokens_checked;
                trace_.state_mismatches += replay.state_mismatches;
                if (replay.legal_prefix >= 2) {
                    const std::size_t at = kActionTokens + (spec.layout == Layout::state_action_value ? 1U : 0U) +
                                           (spec.layout == Layout::action_only ? 0U : kStateTokens);
                    replies.insert({future[at], future[at + 1], future[at + 2]});
                }
                if (config_.correction == Correction::rerank)
                    weight = 1.0 + replay.legal_prefix;
            }
        }
        for (std::size_t i = 0; i < root.size(); ++i)
            accumulated[i] += weight * root[i];
        total_weight += weight;
    }

    std::size_t best = 0;
    if (total_weight > 0.0) {
        for (std::size_t i = 0; i < accumulated.size(); ++i) {
            accumulated[i] /= total_weight;
            if (accumulated[i] > 0.0)
                trace_.root_entropy -= accumulated[i] * std::log(accumulated[i]);
            if (accumulated[i] > accumulated[best])
                best = i; // 同点は生成順で先の手
        }
        trace_.root_probability = accumulated;
    } else {
        trace_.fallback = true;
        trace_.root_probability.assign(moves.size(), 1.0 / static_cast<double>(moves.size()));
    }
    trace_.reply_diversity = replies.size();
    trace_.root_moves = moves;
    result.best_move = moves[best];
    result.nodes = trace_.forward_passes;
    result.depth = static_cast<unsigned>(spec.horizon);
    static constexpr const char* kReasons[] = {"completed", "time_limit", "node_limit", "cancelled", "terminal"};
    result.info = std::string("stop=") + kReasons[static_cast<int>(trace_.stop)] +
                  " steps=" + std::to_string(trace_.steps_completed) + (trace_.fallback ? " fallback" : "");
    return result;
}

} // namespace kadoka::diffu_search
