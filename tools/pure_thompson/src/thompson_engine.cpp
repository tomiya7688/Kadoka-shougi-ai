#include "kadoka/thompson/thompson_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/thompson/thompson_sampling.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::thompson {

namespace {

// 事後平均 0.5 を評価値 0 として扱うための基準値
constexpr double kNeutralMean = 0.5;

/*
{
  "責務": { "repetition_outcome": "千日手の判定結果を、根の手番から見た終わり方に変換する" },
  "処理": ["連続王手の千日手は反則側の負け", "通常の千日手は真の引き分け"],
  "引数": { "status": "Core の千日手判定結果", "root": "根局面の手番" },
  "戻り値": { "outcome": "千日手でなければ空" }
}
*/
std::optional<RolloutOutcome> repetition_outcome(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return RolloutOutcome::Draw;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? RolloutOutcome::Loss : RolloutOutcome::Win;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? RolloutOutcome::Loss : RolloutOutcome::Win;
    }
    return std::nullopt;
}

/*
{
  "責務": { "terminal_outcome": "終端の判定を、根の手番から見た終わり方に変換する" },
  "引数": { "terminal": "Core の終端判定結果", "root": "根局面の手番" },
  "戻り値": { "outcome": "勝敗が無ければ Draw" }
}
*/
RolloutOutcome terminal_outcome(const TerminalPositionResult& terminal, Color root) {
    const double reward = root_reward(terminal, root);
    if (reward == kNeutralMean) {
        return RolloutOutcome::Draw;
    }
    return reward > kNeutralMean ? RolloutOutcome::Win : RolloutOutcome::Loss;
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

} // namespace

/*
{
  "責務": { "learning_reward": "終わり方を事後分布へ与える報酬に変換する" },
  "引数": { "outcome": "終わり方", "policy": "手数打ち切りの扱い" },
  "戻り値": { "reward": "更新しない場合は空" }
}
*/
std::optional<double> learning_reward(RolloutOutcome outcome, TruncationPolicy policy) noexcept {
    switch (outcome) {
    case RolloutOutcome::Win:
        return 1.0;
    case RolloutOutcome::Loss:
        return 0.0;
    case RolloutOutcome::Draw:
        return kNeutralMean;
    case RolloutOutcome::PlyLimit:
        break;
    case RolloutOutcome::TimeLimit:
    case RolloutOutcome::Cancelled:
        return std::nullopt;
    }
    switch (policy) {
    case TruncationPolicy::Half:
        return kNeutralMean;
    case TruncationPolicy::Exclude:
        return std::nullopt;
    case TruncationPolicy::Pessimistic:
        return 0.0;
    case TruncationPolicy::Optimistic:
        return 1.0;
    }
    return std::nullopt;
}

/*
{
  "責務": { "run_rollout": "一様ランダム着手で終局・打ち切り・中断まで進める" },
  "処理": [
    "中断旗、時間上限、終端、千日手、最大手数の順に確かめてから 1 手進める",
    "合法手が 0 の未終端は Core の判定と矛盾するため、安全側の引き分けとする"
  ],
  "引数": {
    "history": "作業用の局面履歴",
    "root": "根局面の手番",
    "rng": "着手選択の乱数列",
    "max_plies": "最大手数",
    "cancel": "中断旗",
    "started": "探索開始時刻",
    "time_limit": "時間上限"
  },
  "戻り値": { "result": "終わり方と指した手数" },
  "副作用": { "状態": "rng を進め、history を伸ばす" },
  "エラー": { "std::invalid_argument": "history が空" },
  "補足": ["千日手は同一局面が 4 回必要なため、履歴が 13 局面未満なら判定を省く"]
}
*/
RolloutResult run_rollout(std::vector<Position>& history, Color root, DeterministicRng& rng, std::uint32_t max_plies,
                          const std::atomic<bool>& cancel, std::chrono::steady_clock::time_point started,
                          const std::optional<std::chrono::milliseconds>& time_limit) {
    if (history.empty()) {
        throw std::invalid_argument("rollout history must not be empty");
    }
    for (std::uint32_t ply = 0;; ++ply) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {RolloutOutcome::Cancelled, ply};
        }
        if (elapsed_over(started, time_limit)) {
            return {RolloutOutcome::TimeLimit, ply};
        }
        const Position& current = history.back();
        // 終局は Core の判定を優先する
        const TerminalPositionResult terminal = adjudicate_terminal_position(current);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            return {terminal_outcome(terminal, root), ply};
        }
        // 千日手は Core の判定を使う。4 回出現には少なくとも 13 局面が要る
        if (history.size() >= 13) {
            const auto repeated = repetition_outcome(adjudicate_repetition(history).status, root);
            if (repeated) {
                return {*repeated, ply};
            }
        }
        // 終局でないことを確かめた後で打ち切る
        if (ply >= max_plies) {
            return {RolloutOutcome::PlyLimit, ply};
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            return {RolloutOutcome::Draw, ply};
        }
        Position next = current.after_move(moves[rng.next_index(moves.size())]);
        history.push_back(std::move(next));
    }
}

/*
{
  "責務": { "root_reward": "終端の判定を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら 1、そうでなければ 0",
    "敗者があれば、敗者が根の手番なら 0、そうでなければ 1",
    "どちらも無ければ 0.5"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬" }
}
*/
double root_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : 0.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? 0.0 : 1.0;
    }
    return kNeutralMean;
}

/*
{
  "責務": { "ThompsonSamplingEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "予算と乱数の設定" }
}
*/
ThompsonSamplingEngine::ThompsonSamplingEngine(ThompsonEngineConfig config) : config_(config) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_thompson_sampling" }
}
*/
std::string ThompsonSamplingEngine::name() const {
    return "pure_thompson_sampling";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult ThompsonSamplingEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    return search_with_history(position, limits, std::span<const Position>(single, 1)).result;
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool ThompsonSamplingEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、探索結果だけを返す" },
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult ThompsonSamplingEngine::search(const SearchRequest& request) {
    return search_report(request).result;
}

/*
{
  "責務": { "search_report": "履歴を検証して探索し、候補別記録も返す" },
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "report": "探索結果と候補別記録" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
ThompsonReport ThompsonSamplingEngine::search_report(const SearchRequest& request) {
    if (request.history.positions.empty() ||
        !detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_with_history(request.position, request.limits, request.history.positions);
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void ThompsonSamplingEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void ThompsonSamplingEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool ThompsonSamplingEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "search_with_history": "Thompson sampling で候補手を評価し、事後平均が最大の合法手を返す探索本体" },
  "処理": [
    "根の終端判定が終端なら指さずに返す",
    "合法手を列挙し、先頭を fallback として確保する",
    "試行ごとに中断・時間上限を確かめ、候補を選び、rollout の終わり方を候補別に数える",
    "learning_reward が値を返す終わり方だけで事後分布を更新する",
    "更新済みの候補のうち事後平均が最大の手を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。depth_limit は使わない（#488）",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "report": "探索結果と候補別記録" },
  "補足": [
    "中断した rollout は記録だけして、更新にも nodes にも含めない",
    "Exclude で更新しない打ち切りは nodes（予算）に含める"
  ]
}
*/
ThompsonReport ThompsonSamplingEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                           std::span<const Position> history) {
    ThompsonReport report;
    SearchResult& result = report.result;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "pure_thompson_sampling stop=terminal";
        return report;
    }

    // 合法手は Core の列挙だけを使い、先頭を fallback として最初に確保する
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "pure_thompson_sampling stop=no_legal_moves";
        return report;
    }
    result.best_move = moves.front();
    result.depth = 1;
    report.arms.resize(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        report.arms[index].move = moves[index];
    }

    // node_limit が無ければ既定の rollout 数を上限にし、探索を必ず終わらせる
    const std::uint64_t node_budget = limits.node_limit.value_or(config_.default_node_limit);
    const Color root = position.side_to_move();
    ThompsonSelector selector(moves.size(), config_.seed);

    std::uint64_t trials = 0;
    ArmStats total;
    std::string stop = "node_limit";
    while (trials < node_budget) {
        // 各試行の前に中断旗と時間上限を確かめる
        if (cancel_requested()) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        const std::size_t arm = selector.select_arm();
        std::vector<Position> rollout_history(history.begin(), history.end());
        rollout_history.reserve(history.size() + config_.max_rollout_plies + 1);
        rollout_history.push_back(position.after_move(moves[arm]));
        const RolloutOutcome outcome = run_rollout(rollout_history, root, selector.rng(), config_.max_rollout_plies,
                                                   cancel_, started, limits.time_limit)
                                           .outcome;
        ArmStats& stats = report.arms[arm];
        if (outcome == RolloutOutcome::Cancelled) {
            ++stats.cancels;
            stop = "cancel";
            break;
        }
        if (outcome == RolloutOutcome::TimeLimit) {
            ++stats.time_limits;
            stop = "time_limit";
            break;
        }
        // 終わり方ごとの数を候補別と全体の両方へ足す
        for (ArmStats* counter : {&stats, &total}) {
            counter->wins += outcome == RolloutOutcome::Win;
            counter->losses += outcome == RolloutOutcome::Loss;
            counter->draws += outcome == RolloutOutcome::Draw;
            counter->ply_limits += outcome == RolloutOutcome::PlyLimit;
        }
        const std::optional<double> reward = learning_reward(outcome, config_.truncation);
        if (reward) {
            selector.update(arm, *reward);
        }
        ++trials;
    }

    for (std::size_t index = 0; index < moves.size(); ++index) {
        report.arms[index].posterior = selector.posterior(index);
    }
    // 更新済みの候補のうち事後平均が最大の手を選ぶ。無ければ fallback のまま
    const std::optional<std::size_t> best = selector.best_mean_arm();
    if (best) {
        const double mean = selector.posterior(*best).mean();
        result.best_move = moves[*best];
        result.score_cp = static_cast<std::int32_t>(
            std::lround((mean - kNeutralMean) * 2.0 * static_cast<double>(config_.score_scale_cp)));
    }
    result.nodes = trials;
    result.info = "pure_thompson_sampling stop=" + stop + " trials=" + std::to_string(trials) +
                  " wins=" + std::to_string(total.wins) + " losses=" + std::to_string(total.losses) +
                  " draws=" + std::to_string(total.draws) + " ply_limit=" + std::to_string(total.ply_limits);
    return report;
}

} // namespace kadoka::shogi::thompson
