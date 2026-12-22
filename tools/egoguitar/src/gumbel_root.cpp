#include "kadoka/egoguitar/gumbel_root.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::egoguitar {

namespace {

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;

// rollout 用の乱数を Gumbel ノイズの列からずらすための定数（seed を変えても両者が重ならないようにする）
constexpr std::uint64_t kRolloutSeedSalt = 0x9E3779B97F4A7C15ULL;

/*
{
  "責務": { "validate_config": "探索規則の値が仕様の範囲内かを確かめる" },
  "処理": [
    "initial_candidates が 0 なら例外",
    "score_scale_cp が 1 未満なら例外",
    "c_scale が正の有限値でなければ例外",
    "c_visit が 0 未満か非有限なら例外"
  ],
  "引数": { "config": "確かめる探索規則" },
  "副作用": { "なし": "値は変更しない" },
  "エラー": { "std::invalid_argument": "範囲外の値がある場合" }
}
*/
void validate_config(const EgoGuitarConfig& config) {
    if (config.initial_candidates == 0) {
        throw std::invalid_argument("egoguitar initial_candidates must be at least 1");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("egoguitar score_scale_cp must be at least 1");
    }
    if (!std::isfinite(config.c_scale) || config.c_scale <= 0.0) {
        throw std::invalid_argument("egoguitar c_scale must be a positive finite value");
    }
    if (!std::isfinite(config.c_visit) || config.c_visit < 0.0) {
        throw std::invalid_argument("egoguitar c_visit must be a non-negative finite value");
    }
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "探索を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point start, const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - start >= *limit;
}

/*
{
  "責務": { "unit_from_bits": "64 ビットの乱数から (0,1) の開区間の実数を作る" },
  "処理": ["上位 53 ビットに 0.5 を足して 2^53 で割る。0 と 1 を取らないため、Gumbel の二重対数が有限になる"],
  "引数": { "bits": "一様な 64 ビットの乱数" },
  "戻り値": { "unit": "(0,1) の実数" }
}
*/
double unit_from_bits(std::uint64_t bits) {
    return (static_cast<double>(bits >> 11) + 0.5) / 9007199254740992.0;
}

/*
{
  "責務": { "gumbel_noise": "一様な実数 u から Gumbel(0,1) のノイズ -log(-log(u)) を作る" },
  "引数": { "unit": "(0,1) の一様な実数" },
  "戻り値": { "gumbel": "Gumbel ノイズ" }
}
*/
double gumbel_noise(double unit) {
    return -std::log(-std::log(unit));
}

/*
{
  "責務": { "RolloutRng": "seed から決まる乱数列で、rollout の一様な添字を返す" },
  "処理": ["std::mt19937_64 の値を使い、割り切れない端の値は棄却して引き直す（移植性のため std::uniform_int_distribution は使わない）"],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" }
}
*/
class RolloutRng {
  public:
    /*
    {
      "責務": { "RolloutRng": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit RolloutRng(std::uint64_t seed) : engine_(seed) {}

    /*
    {
      "責務": { "next_index": "[0, count) の一様な添字を返す" },
      "引数": { "count": "添字の個数。1 以上であること" },
      "戻り値": { "index": "0 以上 count 未満の添字" },
      "副作用": { "engine_": "乱数列を進める" }
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count) {
        const std::uint64_t range = static_cast<std::uint64_t>(count);
        const std::uint64_t threshold = (0ULL - range) % range;
        while (true) {
            const std::uint64_t value = engine_();
            if (value >= threshold) {
                return static_cast<std::size_t>(value % range);
            }
        }
    }

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "terminal_root_reward": "Core の終端判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら +1、そうでなければ -1",
    "敗者があれば、敗者が根の手番なら -1、そうでなければ +1",
    "どちらも無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" }
}
*/
double terminal_root_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : -1.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "repetition_root_reward": "Core の千日手判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "通常の千日手（Draw）と None は 0",
    "先手の連続王手の反則なら、先手が根ならば -1、後手が根ならば +1",
    "後手の連続王手の反則なら、後手が根ならば -1、先手が根ならば +1"
  ],
  "引数": {
    "status": "Core の千日手判定の結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬" }
}
*/
double repetition_root_reward(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
    case RepetitionStatus::Draw:
        return 0.0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -1.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "static_root_value": "固定の駒価値評価（MaterialEvaluator）を根視点の [-1,1] へ写す" },
  "処理": [
    "手番側視点の評価値を、根視点へ符号を合わせる",
    "scale_cp で割り、[-1,1] の範囲に丸める"
  ],
  "引数": {
    "position": "評価する局面",
    "root": "根局面の手番",
    "scale_cp": "換算の除数（1 以上であること）"
  },
  "戻り値": { "value": "根視点の固定評価値。[-1,1]" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
double static_root_value(const Position& position, Color root, std::int32_t scale_cp) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    const double mover_view = static_cast<double>(evaluator.evaluate(position));
    const double root_view = position.side_to_move() == root ? mover_view : -mover_view;
    return std::clamp(root_view / static_cast<double>(scale_cp), -1.0, 1.0);
}

/*
{
  "責務": { "run_rollout": "根の手を指した後の局面から、seed 付きの一様ランダム着手で終局または打ち切りまで進め、根視点の報酬を返す" },
  "処理": [
    "各手の前に中断旗と時間上限を確かめ、立っていれば空を返す",
    "終端なら Core の終端判定から報酬を作る",
    "履歴が 13 局面以上なら Core の千日手判定を使う",
    "rollout_cap に達したら固定の静的評価値を返す",
    "合法手を列挙し、乱数で 1 手を選んで進める"
  ],
  "引数": {
    "history": "根の手を指した直後までの局面履歴。rollout 中の局面を末尾へ足す作業用の列",
    "root": "根局面の手番",
    "rng": "rollout の着手選択に使う乱数列",
    "rollout_cap": "打ち切りまでの最大手数",
    "scale_cp": "静的評価値を [-1,1] へ写す除数",
    "started": "探索を始めた時刻",
    "time_limit": "時間上限。空なら上限なし",
    "cancel": "中断旗"
  },
  "戻り値": { "reward": "根の手番から見た報酬。中断または時間切れなら空" },
  "副作用": { "状態": "rng の乱数列を進め、history を伸ばす" },
  "補足": ["合法手が 0 の未終端は Core の判定と矛盾するため、安全側の引分として 0 を返す"]
}
*/
std::optional<double> run_rollout(std::vector<Position>& history, Color root, RolloutRng& rng,
                                  std::uint32_t rollout_cap, std::int32_t scale_cp,
                                  std::chrono::steady_clock::time_point started,
                                  const std::optional<std::chrono::milliseconds>& time_limit,
                                  const std::atomic<bool>& cancel) {
    for (std::uint32_t ply = 0;; ++ply) {
        if (cancel.load(std::memory_order_relaxed) || elapsed_over(started, time_limit)) {
            return std::nullopt;
        }
        const Position current = history.back();
        const TerminalPositionResult terminal = adjudicate_terminal_position(current);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            return terminal_root_reward(terminal, root);
        }
        if (history.size() >= kRepetitionMinHistory) {
            const RepetitionResult repetition = adjudicate_repetition(history);
            if (repetition.status != RepetitionStatus::None) {
                return repetition_root_reward(repetition.status, root);
            }
        }
        if (ply >= rollout_cap) {
            return static_root_value(current, root, scale_cp);
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            return 0.0;
        }
        history.push_back(current.after_move(moves[rng.next_index(moves.size())]));
    }
}

/*
{
  "責務": { "completed_q_scores": "各候補の completed Q を求め、Gumbel 論文の式で最終スコアを更新する" },
  "処理": [
    "試行済みの手は平均報酬、未試行の手は試行済みの候補の平均（無ければ 0）を Q とする",
    "sigma(q) = (c_visit + max_visits) * c_scale * q を足す",
    "score = gumbel + prior_logit + sigma(Q)。候補でない手は gumbel + prior_logit のまま"
  ],
  "引数": {
    "arms": "根の手ごとの内訳（score を書き換える）",
    "config": "c_visit と c_scale を含む探索規則"
  },
  "副作用": { "arms": "各手の score を更新する" }
}
*/
void update_scores(std::vector<GumbelArmStats>& arms, const EgoGuitarConfig& config) {
    double visited_sum = 0.0;
    std::uint64_t visited_count = 0;
    std::uint64_t max_visits = 0;
    for (const GumbelArmStats& arm : arms) {
        if (!arm.candidate) {
            continue;
        }
        max_visits = std::max(max_visits, arm.visits);
        if (arm.visits > 0) {
            visited_sum += arm.reward_sum / static_cast<double>(arm.visits);
            visited_count += 1;
        }
    }
    const double mixed = visited_count > 0 ? visited_sum / static_cast<double>(visited_count) : 0.0;
    const double scale = (config.c_visit + static_cast<double>(max_visits)) * config.c_scale;
    for (GumbelArmStats& arm : arms) {
        const double base = arm.gumbel + arm.prior_logit;
        if (!arm.candidate) {
            arm.score = base;
            continue;
        }
        const double q = arm.visits > 0 ? arm.reward_sum / static_cast<double>(arm.visits) : mixed;
        arm.score = base + scale * q;
    }
}

} // namespace

/*
{
  "責務": { "run_gumbel_root": "根の合法手を Gumbel 選抜と Sequential Halving で絞り、残った手の中から最終の手を選ぶ探索本体" },
  "処理": [
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "seed から各合法手の Gumbel ノイズを作り、logit + gumbel が大きい順に initial_candidates 個（予算未満なら予算の数）を候補にする",
    "候補が 1 個、または予算が 0 なら simulation せずにその時点の先頭候補を返す",
    "各 round で残り候補へ残予算を均等配分し、simulation ごとに根視点の rollout 報酬を集計する",
    "round の終わりに score の高い半分（切り上げ）を残す。残りが 1 個になるか予算が尽きるまで繰り返す",
    "各 simulation の前に中断旗と時間上限を確かめ、立っていれば停止して、その時点で残っている候補から最良の手を返す",
    "最終判定は残った候補の score（gumbel + prior_logit + sigma(completed Q)）の最大。同点は先頭"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は simulation 総数の上限（無ければ config.budget）",
    "config": "固定の探索規則",
    "cancel": "中断旗",
    "prior_logits": "根の合法手の順に並ぶ事前 logit。空なら全て 0（一様）"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、round 数、停止理由" },
  "副作用": { "なし": "局面・履歴は変更しない。乱数は呼び出しごとに seed から作り直す" },
  "エラー": {
    "std::invalid_argument": "履歴が空、末尾が局面と不一致、規則の値が範囲外、prior_logits の長さ不一致や非有限値"
  },
  "補足": [
    "停止理由は budget_exhausted・completed・single_candidate・time_limit・cancel・terminal・no_legal_moves のいずれか",
    "予算が候補数より少ない場合は候補数を予算に合わせて縮小する。残りの手は simulation を受けず、最終判定の対象にもならない",
    "終局・千日手は Core の判定を使う。事前分布は現状一様（NN prior は #312 の後続）"
  ]
}
*/
GumbelOutcome run_gumbel_root(const Position& position, std::span<const Position> history, const SearchLimits& limits,
                              const EgoGuitarConfig& config, const std::atomic<bool>& cancel,
                              std::span<const double> prior_logits) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    validate_config(config);
    GumbelOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "ego_guitar_machine stop=terminal";
        return outcome;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "ego_guitar_machine stop=no_legal_moves";
        return outcome;
    }
    if (!prior_logits.empty()) {
        if (prior_logits.size() != moves.size()) {
            throw std::invalid_argument("egoguitar prior_logits must match the number of legal moves");
        }
        for (const double logit : prior_logits) {
            if (!std::isfinite(logit)) {
                throw std::invalid_argument("egoguitar prior_logits must be finite");
            }
        }
    }

    const Color root = position.side_to_move();
    const std::size_t arm_count = moves.size();

    // Gumbel ノイズは seed から一度だけ作る。同じ seed なら毎回同じ並びになる
    std::mt19937_64 noise_engine(config.seed);
    outcome.arms.resize(arm_count);
    for (std::size_t index = 0; index < arm_count; ++index) {
        GumbelArmStats& arm = outcome.arms[index];
        arm.move = moves[index];
        arm.prior_logit = prior_logits.empty() ? 0.0 : prior_logits[index];
        arm.gumbel = gumbel_noise(unit_from_bits(noise_engine()));
    }

    // 予算は node_limit 優先。候補数は予算を超えないように縮める
    const std::uint64_t budget = limits.node_limit.value_or(config.budget);
    std::vector<std::size_t> order(arm_count);
    for (std::size_t index = 0; index < arm_count; ++index) {
        order[index] = index;
    }
    std::stable_sort(order.begin(), order.end(), [&outcome](std::size_t lhs, std::size_t rhs) {
        return outcome.arms[lhs].gumbel + outcome.arms[lhs].prior_logit >
               outcome.arms[rhs].gumbel + outcome.arms[rhs].prior_logit;
    });
    std::size_t candidate_count = std::min<std::size_t>(config.initial_candidates, arm_count);
    if (budget < candidate_count) {
        candidate_count = static_cast<std::size_t>(budget);
    }
    // 予算が 0 なら候補の先頭をそのまま返す（simulation は行わない）
    if (candidate_count == 0) {
        candidate_count = 1;
    }
    std::vector<std::size_t> survivors(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(candidate_count));
    for (const std::size_t index : survivors) {
        outcome.arms[index].candidate = true;
    }
    update_scores(outcome.arms, config);

    // 停止理由は途中で決まる。最終の手は残った候補から選ぶ
    std::string stop = "completed";
    std::uint64_t used = 0;
    if (budget == 0) {
        stop = "budget_exhausted";
    } else if (survivors.size() == 1) {
        stop = "single_candidate";
    }

    // Sequential Halving の round 数は ceil(log2(候補数))
    unsigned total_phases = 0;
    for (std::size_t size = survivors.size(); size > 1; size = (size + 1) / 2) {
        total_phases += 1;
    }
    unsigned phases_left = total_phases;
    bool interrupted = false;
    RolloutRng rollout_rng(config.seed ^ kRolloutSeedSalt);

    while (survivors.size() > 1 && budget > 0 && !interrupted) {
        if (used >= budget) {
            stop = "budget_exhausted";
            break;
        }
        // 残予算を残り round と残り候補へ均等に配る（最低 1 回）
        const std::uint64_t remaining = budget - used;
        const std::uint64_t per_arm =
            std::max<std::uint64_t>(1, remaining / (static_cast<std::uint64_t>(phases_left) * survivors.size()));
        for (const std::size_t index : survivors) {
            for (std::uint64_t visit = 0; visit < per_arm && used < budget && !interrupted; ++visit) {
                if (cancel.load(std::memory_order_relaxed)) {
                    stop = "cancel";
                    interrupted = true;
                    break;
                }
                if (elapsed_over(started, limits.time_limit)) {
                    stop = "time_limit";
                    interrupted = true;
                    break;
                }
                std::vector<Position> rollout_history(history.begin(), history.end());
                rollout_history.reserve(history.size() + config.rollout_cap + 1);
                rollout_history.push_back(position.after_move(moves[index]));
                const std::optional<double> reward =
                    run_rollout(rollout_history, root, rollout_rng, config.rollout_cap, config.score_scale_cp, started,
                                limits.time_limit, cancel);
                if (!reward) {
                    // 途中で打ち切られた simulation の結果は捨てる
                    stop = cancel.load(std::memory_order_relaxed) ? "cancel" : "time_limit";
                    interrupted = true;
                    break;
                }
                outcome.arms[index].visits += 1;
                outcome.arms[index].reward_sum += *reward;
                ++used;
            }
            if (interrupted) {
                break;
            }
        }
        if (interrupted) {
            break;
        }
        // round の終わり: score の高い半分（切り上げ）を残す。同点は先に並んだ手を残す
        update_scores(outcome.arms, config);
        std::stable_sort(survivors.begin(), survivors.end(), [&outcome](std::size_t lhs, std::size_t rhs) {
            return outcome.arms[lhs].score > outcome.arms[rhs].score;
        });
        survivors.resize((survivors.size() + 1) / 2);
        outcome.phases += 1;
        phases_left -= 1;
        if (survivors.size() == 1) {
            stop = "completed";
        }
    }

    // 最終判定: 残った候補の score の最大。同点は残った並びの先頭
    update_scores(outcome.arms, config);
    std::size_t best = survivors.front();
    for (const std::size_t index : survivors) {
        if (outcome.arms[index].score > outcome.arms[best].score) {
            best = index;
        }
    }
    const GumbelArmStats& chosen = outcome.arms[best];
    const double chosen_q = chosen.visits > 0 ? chosen.reward_sum / static_cast<double>(chosen.visits) : 0.0;
    outcome.result.best_move = chosen.move;
    outcome.result.score_cp =
        static_cast<std::int32_t>(std::lround(chosen_q * static_cast<double>(config.score_scale_cp)));
    outcome.result.nodes = used;
    outcome.result.depth = 1;
    outcome.result.info = "ego_guitar_machine stop=" + stop + " sims=" + std::to_string(used) +
                          " candidates=" + std::to_string(candidate_count) +
                          " phases=" + std::to_string(outcome.phases) + "/" + std::to_string(total_phases) +
                          " budget=" + std::to_string(budget) + " seed=" + std::to_string(config.seed);
    outcome.stop = stop;
    return outcome;
}

/*
{
  "責務": { "EgoGuitarMachineEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "固定の探索規則" },
  "エラー": { "std::invalid_argument": "規則の値が範囲外" }
}
*/
EgoGuitarMachineEngine::EgoGuitarMachineEngine(EgoGuitarConfig config) : config_(config) {
    validate_config(config_);
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "ego_guitar_machine" }
}
*/
std::string EgoGuitarMachineEngine::name() const {
    return "ego_guitar_machine";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": { "position": "探索対象の局面", "limits": "探索の上限" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult EgoGuitarMachineEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool EgoGuitarMachineEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する。rollout の千日手判定へ実対局の履歴を渡す" },
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult EgoGuitarMachineEngine::search(const SearchRequest& request) {
    return run_gumbel_root(request.position, request.history.positions, request.limits, config_, cancel_).result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる" }
}
*/
void EgoGuitarMachineEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void EgoGuitarMachineEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool EgoGuitarMachineEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::shogi::egoguitar
