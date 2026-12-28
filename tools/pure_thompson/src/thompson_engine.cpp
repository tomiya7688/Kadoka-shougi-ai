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

} // namespace

/*
{
  "責務": { "repetition_outcome":"千日手の判定結果を、根の手番から見た rollout の結果に変換する（#541）" },
  "処理": [
    "千日手でなければ空",
    "Core の引分判定は TrueDraw（真の引分）",
    "連続王手の千日手は、反則側が根の手番なら Loss、相手なら Win"
  ],
  "引数": {
    "status": "Core の千日手判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "outcome": "根の手番から見た結果。千日手でなければ空" }
}
*/
std::optional<RolloutOutcome> repetition_outcome(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
        return std::nullopt;
    case RepetitionStatus::Draw:
        return RolloutOutcome::TrueDraw;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? RolloutOutcome::Loss : RolloutOutcome::Win;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? RolloutOutcome::Loss : RolloutOutcome::Win;
    }
    return std::nullopt;
}

namespace {

/*
{
  "責務": { "terminal_outcome":"Core の終端判定を、根の手番から見た rollout の結果に変換する（#541）" },
  "処理": [
    "勝者があれば、勝者が根の手番なら Win、そうでなければ Loss",
    "敗者があれば、敗者が根の手番なら Loss、そうでなければ Win",
    "どちらも無ければ Core の終局として矛盾するため Undetermined（真の引分とは数えない）"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "outcome": "根の手番から見た結果" }
}
*/
RolloutOutcome terminal_outcome(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? RolloutOutcome::Win : RolloutOutcome::Loss;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? RolloutOutcome::Loss : RolloutOutcome::Win;
    }
    return RolloutOutcome::Undetermined;
}

/*
{
  "責務": { "run_rollout": "根の手を指した後の局面から、seed 付きの一様ランダム着手で終局まで進め、結果の種類を返す（#541）" },
  "処理": [
    "各手の前に中断旗を確かめ、立っていれば Cancelled を返す",
    "終端なら終端判定から結果を作る",
    "履歴に今の局面を足し、Core の千日手判定が出ればその結果を返す",
    "未終端で合法手が 0 なら Core の判定と矛盾するため Undetermined を返す",
    "未終端なら乱数で 1 手を選んで進める",
    "max_rollout_plies に達したら Truncated（打ち切り）を返す"
  ],
  "引数": {
    "history": "根の手を指した直後までの局面履歴。rollout 中の局面を末尾へ足す作業用の列",
    "root": "根局面の手番",
    "rng": "rollout の着手選択に使う乱数列",
    "max_plies": "打ち切りまでの最大手数",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "根の手番から見た結果。中断なら Cancelled" },
  "副作用": { "状態": "rng の乱数列を進め、history を伸ばす" },
  "補足": [
    "千日手は同一局面が 4 回必要なため、履歴が 13 局面未満なら判定を省く",
    "Truncated と Undetermined は呼び出し側で未完了として扱う（#541）"
  ]
}
*/
RolloutOutcome run_rollout(std::vector<Position>& history, Color root, DeterministicRng& rng, std::uint32_t max_plies,
                           const std::atomic<bool>& cancel) {
    for (std::uint32_t ply = 0; ply < max_plies; ++ply) {
        if (cancel.load(std::memory_order_relaxed)) {
            return RolloutOutcome::Cancelled;
        }
        const Position& current = history.back();
        // 終局は Core の判定を優先する
        const TerminalPositionResult terminal = adjudicate_terminal_position(current);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            return terminal_outcome(terminal, root);
        }
        // 千日手は Core の判定を使う。4 回出現には少なくとも 13 局面が要る
        if (history.size() >= 13) {
            const std::optional<RolloutOutcome> repeated =
                repetition_outcome(adjudicate_repetition(history).status, root);
            if (repeated) {
                return *repeated;
            }
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            // 合法手が無いのに Core が未終局と判定したため、矛盾として未確定にする
            return RolloutOutcome::Undetermined;
        }
        Position next = current.after_move(moves[rng.next_index(moves.size())]);
        history.push_back(std::move(next));
    }
    // 最大手数に達した。勝敗は未確定であり、真の引分ではない
    return RolloutOutcome::Truncated;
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
  "責務": { "sensitivity_mean": "未完了の結果を値 x と置いたときの、候補の全試行の平均を返す（感度分析の 1 点。#541）" },
  "処理": [
    "中断を除く試行数が 0 なら空を返す",
    "完了の平均 m を Win と TrueDraw の件数から求める。完了が無ければ m は使わない",
    "c × m + (1 − c) × x を返す。c は完了率"
  ],
  "引数": {
    "arm": "候補別の報告",
    "x": "未完了の結果の値。[0,1]"
  },
  "戻り値": { "mean": "x を与えたときの全試行の平均。試行が無ければ空" },
  "例外": { "std::invalid_argument": "x が [0,1] の外、または NaN のとき" },
  "副作用": { "状態": "なし" }
}
*/
std::optional<double> sensitivity_mean(const ArmReport& arm, double x) {
    if (std::isnan(x) || x < 0.0 || x > 1.0) {
        throw std::invalid_argument("sensitivity_mean requires x in [0, 1]");
    }
    const std::uint64_t completed = arm.tally.completed();
    const std::uint64_t attempted = completed + arm.tally.incomplete();
    if (attempted == 0) {
        return std::nullopt;
    }
    const double rate = static_cast<double>(completed) / static_cast<double>(attempted);
    if (completed == 0) {
        return x;
    }
    const double completed_mean =
        (static_cast<double>(arm.tally.wins) + 0.5 * static_cast<double>(arm.tally.true_draws)) /
        static_cast<double>(completed);
    return rate * completed_mean + (1.0 - rate) * x;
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
  "責務": { "search": "履歴つきの探索要求を処理し、rollout の千日手判定へ実対局の履歴を渡す" },
  "処理": ["search_report に任せ、その探索結果だけを返す"],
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
  "責務": { "search_report": "履歴つき探索を行い、探索結果と候補別の件数・事後分布を返す（#541）" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ std::invalid_argument を投げる",
    "探索本体へ履歴を渡し、候補別の報告を受け取る"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "report": "探索結果と候補別の報告" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
ThompsonSearchReport ThompsonSamplingEngine::search_report(const SearchRequest& request) {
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
  "責務": { "search_with_history": "Thompson sampling で候補手を評価し、事後平均が最大の合法手と候補別の報告を返す探索本体" },
  "処理": [
    "根の終端判定が終端なら指さずに返す",
    "合法手を列挙し、先頭を fallback として確保する",
    "試行ごとに中断・時間上限を確かめ、候補を選び、履歴つき rollout の結果を record で数える",
    "中断された rollout は集計せず、探索を打ち切る",
    "試行済みの候補のうち事後平均が最大の手を返す。候補別の件数・事後分布・比率を報告に入れる"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限。depth_limit は使わない（#488）",
    "history": "実対局の局面履歴。末尾は position と一致する"
  },
  "戻り値": { "report": "探索結果（info に停止理由）と候補別の報告。終局・合法手 0 では arms は空" },
  "補足": ["中断された rollout は record で Cancelled として件数だけ数え、事後分布へは入れない（#541）"]
}
*/
ThompsonSearchReport ThompsonSamplingEngine::search_with_history(const Position& position, const SearchLimits& limits,
                                                                 std::span<const Position> history) {
    ThompsonSearchReport report;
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

    // node_limit が無ければ既定の rollout 数を上限にし、探索を必ず終わらせる
    const std::uint64_t node_budget = limits.node_limit.value_or(config_.default_node_limit);
    const Color root = position.side_to_move();
    ThompsonSelector selector(moves.size(), config_.seed);

    std::uint64_t trials = 0;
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
        const RolloutOutcome outcome =
            run_rollout(rollout_history, root, selector.rng(), config_.max_rollout_plies, cancel_);
        selector.record(arm, outcome, config_.incomplete_policy);
        if (outcome == RolloutOutcome::Cancelled) {
            stop = "cancel";
            break;
        }
        ++trials;
    }

    // 試行済みの候補のうち事後平均が最大の手を選ぶ。試行が無ければ fallback のまま
    const std::optional<std::size_t> best = selector.best_mean_arm();
    if (best) {
        const double mean = selector.posterior(*best).mean();
        result.best_move = moves[*best];
        result.score_cp = static_cast<std::int32_t>(
            std::lround((mean - kNeutralMean) * 2.0 * static_cast<double>(config_.score_scale_cp)));
    }
    result.nodes = trials;
    result.info = "pure_thompson_sampling stop=" + stop + " trials=" + std::to_string(trials);

    // 候補別の報告。選択頻度は全選択回数（中断を含む）に対する割合
    std::uint64_t total_selected = 0;
    for (std::size_t index = 0; index < moves.size(); ++index) {
        total_selected += selector.tally(index).selected;
    }
    report.arms.reserve(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        ArmReport arm_report;
        arm_report.move = moves[index];
        arm_report.tally = selector.tally(index);
        const BetaPosterior& posterior = selector.posterior(index);
        arm_report.alpha = posterior.alpha;
        arm_report.beta = posterior.beta;
        arm_report.mean = posterior.mean();
        arm_report.bounds = selector.value_bounds(index);
        if (total_selected > 0) {
            arm_report.selection_share =
                static_cast<double>(arm_report.tally.selected) / static_cast<double>(total_selected);
        }
        // 完了率と打ち切り率は、中断を除いた試行数を分母にする
        const std::uint64_t attempted = arm_report.tally.completed() + arm_report.tally.incomplete();
        if (attempted > 0) {
            arm_report.completion_rate =
                static_cast<double>(arm_report.tally.completed()) / static_cast<double>(attempted);
            arm_report.truncation_rate =
                static_cast<double>(arm_report.tally.incomplete()) / static_cast<double>(attempted);
        }
        report.arms.push_back(arm_report);
    }
    return report;
}

} // namespace kadoka::shogi::thompson
