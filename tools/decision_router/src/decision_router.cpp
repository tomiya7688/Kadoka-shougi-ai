#include "kadoka/decision_router/decision_router.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::decision_router {

namespace {

// {
//   責務: [elapsed_between: 開始時刻から現在までの経過を、0以上のミリ秒で返す],
//   処理: [1: 差を求める] [2: 負なら0とする],
//   引数: [start: 開始時刻] [now: 現在時刻],
//   戻り値: [elapsed: 0以上の経過ミリ秒],
//   副作用: [なし],
//   エラー: [なし]
// }
std::int64_t elapsed_between(const std::int64_t start, const std::int64_t now) {
    return std::max<std::int64_t>(0, now - start);
}

// {
//   責務: [require_name: Strategy名が空でないことを検査する],
//   処理: [1: 空なら例外を送出する],
//   引数: [name: 検査する名前] [what: 呼び出し元の説明],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [空ならstd::invalid_argument]
// }
void require_name(const std::string& name, const char* what) {
    if (name.empty())
        throw std::invalid_argument(std::string(what) + " は空にできません");
}

// {
//   責務: [status_for: 停止理由を試行の結果の種別へ対応させる],
//   処理: [1: キャンセルならCancelledとする] [2: 時間・計算量ならBudgetExceededとする] [3: それ以外はFailedとする],
//   引数: [reason: 停止理由],
//   戻り値: [status: 試行の結果の種別],
//   副作用: [なし],
//   エラー: [なし]
// }
AttemptStatus status_for(const StopReason reason) {
    switch (reason) {
    case StopReason::Cancelled:
        return AttemptStatus::Cancelled;
    case StopReason::TimeExceeded:
    case StopReason::NodeLimitExceeded:
        return AttemptStatus::BudgetExceeded;
    case StopReason::None:
        break;
    }
    return AttemptStatus::Failed;
}

} // namespace

// {
//   責務: [make_steady_clock: 実行環境の単調時計を、MillisecondClockとして返す],
//   処理: [1: steady_clock の現在値をミリ秒へ変換する] [2: 関数オブジェクトとして返す],
//   引数: [なし],
//   戻り値: [clock: 単調時計],
//   副作用: [なし],
//   エラー: [なし]
// }
MillisecondClock make_steady_clock() {
    return []() -> std::int64_t {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    };
}

// {
//   責務: [validate_budget: BudgetContract の値が契約に合うかを検査する],
//   処理: [1: time_ms が負なら拒否する] [2: node_limit が0なら拒否する] [3: 退避予約が負、または予算を超えるなら拒否する],
//   引数: [budget: 検査する予算],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正ならstd::invalid_argument]
// }
void validate_budget(const BudgetContract& budget) {
    if (budget.time_ms && *budget.time_ms < 0)
        throw std::invalid_argument("時間予算は0以上である必要があります");
    if (budget.node_limit && *budget.node_limit == 0)
        throw std::invalid_argument("計算量の上限は1以上である必要があります");
    if (budget.fallback_reserve_ms) {
        if (*budget.fallback_reserve_ms < 0)
            throw std::invalid_argument("退避予約の時間は0以上である必要があります");
        if (budget.time_ms && *budget.fallback_reserve_ms > *budget.time_ms)
            throw std::invalid_argument("退避予約の時間は時間予算以下である必要があります");
    }
    if (budget.fallback_reserve_nodes && budget.node_limit && *budget.fallback_reserve_nodes > *budget.node_limit)
        throw std::invalid_argument("退避予約の計算量は計算量の上限以下である必要があります");
}

// {
//   責務: [validate_context: DecisionContext の値が決定の前提を満たすかを検査する],
//   処理: [1: 合法手が0なら拒否する] [2: confidence が非有限または0から1の範囲外なら拒否する] [3: 残り時間が負なら拒否する] [4: 残り計算量が0なら拒否する],
//   引数: [ctx: 検査する文脈],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正ならstd::invalid_argument]
// }
void validate_context(const DecisionContext& ctx) {
    if (ctx.legal_move_count == 0)
        throw std::invalid_argument("合法手は1以上である必要があります");
    if (ctx.confidence && (!std::isfinite(*ctx.confidence) || *ctx.confidence < 0.0 || *ctx.confidence > 1.0))
        throw std::invalid_argument("確信度は0以上1以下の有限値である必要があります");
    if (ctx.remaining_time_ms && *ctx.remaining_time_ms < 0)
        throw std::invalid_argument("残り時間は0以上である必要があります");
    if (ctx.remaining_nodes && *ctx.remaining_nodes == 0)
        throw std::invalid_argument("残り計算量は1以上である必要があります");
}

// {
//   責務: [limit_by_context: 1手の予算を、対局全体の残りの値で切り詰める],
//   処理: [1: 時間は予算と残り時間の小さい方とする] [2: 計算量は予算と残り計算量の小さい方とする] [3: キャンセルフラグは予算のものを引き継ぐ],
//   引数: [ctx: 文脈（検査済みであること）] [budget: 1手の予算],
//   戻り値: [limited: 切り詰めた予算],
//   副作用: [なし],
//   エラー: [なし]
// }
BudgetContract limit_by_context(const DecisionContext& ctx, const BudgetContract& budget) {
    BudgetContract limited = budget;
    if (ctx.remaining_time_ms) {
        limited.time_ms = limited.time_ms ? std::min(*limited.time_ms, *ctx.remaining_time_ms) : *ctx.remaining_time_ms;
    }
    if (ctx.remaining_nodes) {
        limited.node_limit =
            limited.node_limit ? std::min(*limited.node_limit, *ctx.remaining_nodes) : *ctx.remaining_nodes;
    }
    return limited;
}

// {
//   責務: [BudgetMeter: 予算と時計を受け取り、開始時刻を記録する],
//   処理: [1: 予算を保持する] [2: 時計を1回読んで開始時刻とする],
//   引数: [budget: 検査済みの予算] [clock: 時計],
//   戻り値: [なし],
//   副作用: [時計を読む],
//   エラー: [なし]
// }
BudgetMeter::BudgetMeter(const BudgetContract& budget, MillisecondClock clock)
    : budget_(budget), clock_(std::move(clock)), start_ms_(clock_()) {}

// {
//   責務: [reason: 現時点で止めるべき理由を返す],
//   処理: [1: キャンセル要求があればCancelledを返す] [2: 経過が時間予算以上ならTimeExceededを返す] [3: 節点数が上限以上ならNodeLimitExceededを返す] [4: それ以外はNoneを返す],
//   引数: [なし],
//   戻り値: [reason: 停止理由],
//   副作用: [時計を読む],
//   エラー: [なし]
// }
StopReason BudgetMeter::reason() const {
    if (budget_.cancel && budget_.cancel->load())
        return StopReason::Cancelled;
    if (budget_.time_ms && elapsed_ms() >= *budget_.time_ms)
        return StopReason::TimeExceeded;
    if (budget_.node_limit && nodes_used_ >= *budget_.node_limit)
        return StopReason::NodeLimitExceeded;
    return StopReason::None;
}

// {
//   責務: [should_stop: 今止めるべきかを返す],
//   処理: [1: reason が None 以外なら true を返す],
//   引数: [なし],
//   戻り値: [stop: 止めるならtrue],
//   副作用: [時計を読む],
//   エラー: [なし]
// }
bool BudgetMeter::should_stop() const {
    return reason() != StopReason::None;
}

// {
//   責務: [add_nodes: Strategyが使った節点数や推論回数を加算する],
//   処理: [1: 節点数に加算する] [2: 上限を超える場合は最大値に飽和させる],
//   引数: [count: 加算する数],
//   戻り値: [なし],
//   副作用: [節点数を更新する],
//   エラー: [なし]
// }
void BudgetMeter::add_nodes(const std::uint64_t count) {
    const std::uint64_t room = std::numeric_limits<std::uint64_t>::max() - nodes_used_;
    nodes_used_ += std::min(count, room);
}

// {
//   責務: [nodes_used: これまでに加算された節点数を返す],
//   引数: [なし],
//   戻り値: [nodes: 節点数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t BudgetMeter::nodes_used() const {
    return nodes_used_;
}

// {
//   責務: [elapsed_ms: 開始からの経過時間を返す],
//   処理: [1: 時計を読む] [2: 開始時刻より前なら0とする],
//   引数: [なし],
//   戻り値: [elapsed: 経過ミリ秒],
//   副作用: [時計を読む],
//   エラー: [なし]
// }
std::int64_t BudgetMeter::elapsed_ms() const {
    return elapsed_between(start_ms_, clock_());
}

// {
//   責務: [ConfidenceRouter: 規則を検査して保持する],
//   処理: [1: 規則が空なら拒否する] [2: below が0より大きく1以下で昇順かを検査する] [3: 名前が空なら拒否する],
//   引数: [config: 振り分け規則],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正ならstd::invalid_argument]
// }
ConfidenceRouter::ConfidenceRouter(RouterConfig config) : config_(std::move(config)) {
    if (config_.rules.empty())
        throw std::invalid_argument("振り分け規則は1つ以上必要です");
    double previous = 0.0;
    for (const RouteRule& rule : config_.rules) {
        if (!(rule.below > previous && rule.below <= 1.0))
            throw std::invalid_argument("規則の上限は0より大きく1以下で、昇順に並べる必要があります");
        require_name(rule.strategy, "規則のStrategy名");
        previous = rule.below;
    }
    require_name(config_.unknown_strategy, "未知の確信度のStrategy名");
    for (const std::string& name : config_.fallbacks)
        require_name(name, "退避先のStrategy名");
}

// {
//   責務: [plan: 文脈に応じた試行の順序（主Strategyと退避順）を返す],
//   処理: [1: 文脈を検査する] [2: 確信度が未知なら unknown_strategy を主にする] [3: 確信度が規則の上限未満の最初の規則を主にする] [4: どの規則にも当たらなければ最後の規則を主にする] [5: 退避順のうち主と違うものを後ろに付ける],
//   引数: [ctx: 検査前の文脈],
//   戻り値: [order: Strategy名の列（先頭が主）],
//   副作用: [なし],
//   エラー: [文脈が不正ならstd::invalid_argument]
// }
std::vector<std::string> ConfidenceRouter::plan(const DecisionContext& ctx) const {
    validate_context(ctx);

    std::string primary = config_.unknown_strategy;
    if (ctx.confidence) {
        primary = config_.rules.back().strategy;
        for (const RouteRule& rule : config_.rules) {
            if (*ctx.confidence < rule.below) {
                primary = rule.strategy;
                break;
            }
        }
    }

    std::vector<std::string> order{primary};
    for (const std::string& name : config_.fallbacks) {
        if (name != primary)
            order.push_back(name);
    }
    return order;
}

// {
//   責務: [config: 保持している規則を返す],
//   引数: [なし],
//   戻り値: [config: 規則と退避順],
//   副作用: [なし],
//   エラー: [なし]
// }
const RouterConfig& ConfidenceRouter::config() const {
    return config_;
}

// {
//   責務: [ComputeOrchestrator: 時計を保持する],
//   処理: [1: 時計を保持する],
//   引数: [clock: 時計],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [なし]
// }
ComputeOrchestrator::ComputeOrchestrator(MillisecondClock clock) : clock_(std::move(clock)) {}

// {
//   責務: [register_strategy: 名前付きのStrategyを登録する],
//   処理: [1: 空の指定を拒否する] [2: 同じ名前の再登録を拒否する] [3: 登録する],
//   引数: [strategy: 登録するStrategy（所有権を渡す）],
//   戻り値: [なし],
//   副作用: [登録簿を更新する],
//   エラー: [nullや同名の登録はstd::invalid_argument]
// }
void ComputeOrchestrator::register_strategy(std::unique_ptr<Strategy> strategy) {
    if (!strategy)
        throw std::invalid_argument("Strategy は空にできません");
    const std::string name = strategy->name();
    require_name(name, "Strategy名");
    if (strategies_.count(name) != 0)
        throw std::invalid_argument("同じ名前のStrategyは登録済みです: " + name);
    strategies_.emplace(name, std::move(strategy));
}

// {
//   責務: [has: 指定の名前のStrategyが登録済みかを返す],
//   引数: [name: Strategy名],
//   戻り値: [registered: 登録済みならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool ComputeOrchestrator::has(const std::string& name) const {
    return strategies_.count(name) != 0;
}

// {
//   責務: [run: 試行順に Strategy を実行し、最初に手を決めたものを採用する],
//   処理: [1: 文脈と予算を検査する] [2: 試行順の名前が全て登録済みか検査する] [3: 予算を文脈で切り詰める] [4: 各Strategyを残りの予算で実行し、結果を記録する] [5: 完了したら採用して返す] [6: 全て失敗したら手の無い結果を返す],
//   引数: [ctx: 文脈] [budget: 1手の予算] [order: 試行順のStrategy名（空でない）],
//   戻り値: [decision: 着手決定の結果と試行の記録],
//   副作用: [Strategyを実行し、時計を読む],
//   エラー: [不正な文脈・予算・空の試行順・未登録の名前はstd::invalid_argument],
//   補足: [全て失敗した時は手を返さない。呼び出し側が合法な既定手を選ぶ]
// }
Decision ComputeOrchestrator::run(const DecisionContext& ctx, const BudgetContract& budget,
                                  const std::vector<std::string>& order) {
    validate_context(ctx);
    validate_budget(budget);
    if (order.empty())
        throw std::invalid_argument("試行順は1つ以上必要です");
    for (const std::string& name : order) {
        if (strategies_.count(name) == 0)
            throw std::invalid_argument("未登録のStrategyです: " + name);
    }

    const BudgetContract limited = limit_by_context(ctx, budget);
    const std::int64_t start_ms = clock_();
    std::uint64_t total_nodes = 0;
    Decision decision;

    for (std::size_t index = 0; index < order.size(); ++index) {
        const std::string& name = order[index];
        const std::int64_t total_elapsed = elapsed_between(start_ms, clock_());

        // 残りの予算を、これまでの試行で使った分だけ減らして次の試行へ渡す。
        BudgetContract remaining = limited;
        if (remaining.time_ms)
            remaining.time_ms = std::max<std::int64_t>(0, *remaining.time_ms - total_elapsed);
        if (remaining.node_limit)
            remaining.node_limit = *remaining.node_limit > total_nodes ? *remaining.node_limit - total_nodes : 0;

        // 先頭のStrategyには、退避先のための予約を残した予算だけを渡す。
        if (index == 0 && order.size() > 1) {
            if (remaining.time_ms && limited.fallback_reserve_ms)
                remaining.time_ms = std::max<std::int64_t>(0, *remaining.time_ms - *limited.fallback_reserve_ms);
            if (remaining.node_limit && limited.fallback_reserve_nodes)
                remaining.node_limit = *remaining.node_limit > *limited.fallback_reserve_nodes
                                           ? *remaining.node_limit - *limited.fallback_reserve_nodes
                                           : 0;
        }

        Attempt attempt;
        attempt.strategy = name;
        BudgetMeter meter(remaining, clock_);

        // 開始前に予算が尽きていれば、Strategyを呼ばずに記録する。
        if (meter.should_stop()) {
            attempt.status = status_for(meter.reason());
        } else {
            try {
                const StrategyResult result = strategies_.at(name)->select(ctx, meter);
                const StopReason stop = meter.reason();
                attempt.nodes_used = meter.nodes_used();
                if (stop != StopReason::None) {
                    attempt.status = status_for(stop);
                    attempt.detail = "予算または要求で停止しました";
                } else if (!result.move_index) {
                    attempt.status = AttemptStatus::Failed;
                    attempt.detail = "手を決められませんでした";
                } else if (*result.move_index >= ctx.legal_move_count) {
                    attempt.status = AttemptStatus::Failed;
                    attempt.detail = "合法手の範囲外の番号を返しました";
                } else {
                    attempt.status = AttemptStatus::Completed;
                }
                if (attempt.status == AttemptStatus::Completed) {
                    attempt.elapsed_ms = elapsed_between(start_ms, clock_());
                    total_nodes += attempt.nodes_used;
                    decision.attempts.push_back(attempt);
                    decision.move_index = result.move_index;
                    decision.strategy = name;
                    decision.confidence = result.confidence;
                    decision.used_fallback = index > 0;
                    decision.total_nodes = total_nodes;
                    decision.total_elapsed_ms = attempt.elapsed_ms;
                    return decision;
                }
            } catch (const std::exception& error) {
                attempt.status = AttemptStatus::Failed;
                attempt.detail = error.what();
                attempt.nodes_used = meter.nodes_used();
            }
        }

        attempt.elapsed_ms = elapsed_between(start_ms, clock_());
        total_nodes += attempt.nodes_used;
        decision.attempts.push_back(attempt);
    }

    decision.total_nodes = total_nodes;
    decision.total_elapsed_ms = elapsed_between(start_ms, clock_());
    return decision;
}

} // namespace kadoka::decision_router
