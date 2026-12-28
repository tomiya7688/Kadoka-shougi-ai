#include "kadoka/decision_router/decision_router.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::decision_router::AttemptStatus;
using kadoka::decision_router::BudgetContract;
using kadoka::decision_router::BudgetMeter;
using kadoka::decision_router::ComputeOrchestrator;
using kadoka::decision_router::ConfidenceRouter;
using kadoka::decision_router::Decision;
using kadoka::decision_router::DecisionContext;
using kadoka::decision_router::MillisecondClock;
using kadoka::decision_router::RouterConfig;
using kadoka::decision_router::RouteRule;
using kadoka::decision_router::StopReason;
using kadoka::decision_router::Strategy;
using kadoka::decision_router::StrategyResult;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_invalid: 関数が std::invalid_argument で拒否することを確かめる],
//   処理: [1: 関数を呼ぶ] [2: invalid_argument が出なければ失敗とする],
//   引数: [action: 呼ぶ関数] [what: 不正入力の説明],
//   戻り値: [なし],
//   副作用: [action の副作用],
//   エラー: [拒否されなければruntime_error]
// }
template <typename Action> void expect_invalid(Action action, const std::string& what) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "不正入力が拒否されませんでした: " + what);
}

// {
//   責務: [ScriptedStrategy: テスト用に振る舞いを差し込める Strategy],
//   処理: [1: 名前を返す] [2: 差し込んだ関数で手を選ぶ],
//   フィールド: [name_: 識別名] [body_: 振る舞い]
// }
class ScriptedStrategy final : public Strategy {
  public:
    using Body = std::function<StrategyResult(const DecisionContext&, BudgetMeter&)>;

    // {
    //   責務: [ScriptedStrategy: 名前と振る舞いを保持する],
    //   引数: [name: 識別名] [body: 振る舞い],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    ScriptedStrategy(std::string name, Body body) : name_(std::move(name)), body_(std::move(body)) {}

    // {
    //   責務: [name: 識別名を返す],
    //   戻り値: [name: 識別名],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return name_;
    }

    // {
    //   責務: [select: 差し込んだ振る舞いで手を選ぶ],
    //   引数: [ctx: 文脈] [meter: 予算と停止判定],
    //   戻り値: [result: 振る舞いの結果],
    //   副作用: [振る舞いに従う],
    //   エラー: [振る舞いの例外をそのまま送出する]
    // }
    [[nodiscard]] StrategyResult select(const DecisionContext& ctx, BudgetMeter& meter) override {
        return body_(ctx, meter);
    }

  private:
    std::string name_;
    Body body_;
};

// {
//   責務: [instant: 指定の時間と計算量を使い、停止の有無によらず手を返す Strategy の振る舞いを作る],
//   処理: [1: 時計を進める] [2: 節点数を加算する] [3: 手と確信度を返す],
//   引数: [now: 共有の時計] [cost_ms: 使う時間] [nodes: 使う節点数] [move: 返す手] [conf: 返す確信度],
//   戻り値: [body: 振る舞い],
//   副作用: [返した関数が時計を進める],
//   エラー: [なし]
// }
ScriptedStrategy::Body instant(std::int64_t* now, std::int64_t cost_ms, std::uint64_t nodes,
                               std::optional<std::uint32_t> move, std::optional<double> conf = std::nullopt) {
    return [=](const DecisionContext&, BudgetMeter& meter) {
        *now += cost_ms;
        meter.add_nodes(nodes);
        return StrategyResult{move, conf};
    };
}

// {
//   責務: [looping: 停止要求が来るまで時間と節点を使い続ける Strategy の振る舞いを作る],
//   処理: [1: 停止判定が真になるまで時計を進め節点を加算する] [2: 手は返さない] [3: 暴走防止として時計が10000を超えたら止める],
//   引数: [now: 共有の時計] [step_ms: 1回に進める時間] [step_nodes: 1回に加算する節点数],
//   戻り値: [body: 振る舞い],
//   副作用: [返した関数が時計を進める],
//   エラー: [なし]
// }
ScriptedStrategy::Body looping(std::int64_t* now, std::int64_t step_ms, std::uint64_t step_nodes) {
    return [=](const DecisionContext&, BudgetMeter& meter) {
        while (!meter.should_stop() && *now <= 10000) {
            *now += step_ms;
            meter.add_nodes(step_nodes);
        }
        return StrategyResult{std::nullopt, std::nullopt};
    };
}

// {
//   責務: [make_router_config: 試験で使う振り分け規則を作る],
//   処理: [1: 確信度0.5未満は deep、それ以外は fast を使う] [2: 未知は fast、退避順は fast] ,
//   引数: [なし],
//   戻り値: [config: 振り分け規則],
//   副作用: [なし],
//   エラー: [なし]
// }
RouterConfig make_router_config() {
    RouterConfig config;
    config.rules = {RouteRule{0.5, "deep"}, RouteRule{1.0, "fast"}};
    config.unknown_strategy = "fast";
    config.fallbacks = {"fast"};
    return config;
}

// {
//   責務: [make_context: 試験用の文脈を作る],
//   処理: [1: 合法手3、確信度を指定値で作る],
//   引数: [confidence: 確信度（未知なら nullopt）],
//   戻り値: [ctx: 文脈],
//   副作用: [なし],
//   エラー: [なし]
// }
DecisionContext make_context(const std::optional<double>& confidence) {
    DecisionContext ctx;
    ctx.state_key = 42;
    ctx.legal_move_count = 3;
    ctx.confidence = confidence;
    return ctx;
}

// {
//   責務: [test_router_selects_by_confidence: 確信度と未知の場合で、主Strategyと退避順が決まることを検査する],
//   処理: [1: 境界の値で試行順を比べる] [2: 未知の確信度を検査する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_router_selects_by_confidence() {
    const ConfidenceRouter router(make_router_config());
    require(router.plan(make_context(0.2)) == std::vector<std::string>({"deep", "fast"}),
            "低い確信度は deep を先頭にする");
    require(router.plan(make_context(0.5)) == std::vector<std::string>({"fast"}), "上限と同じ確信度は次の規則になる");
    require(router.plan(make_context(1.0)) == std::vector<std::string>({"fast"}), "最後の規則は残りを受け持つ");
    require(router.plan(make_context(std::nullopt)) == std::vector<std::string>({"fast"}),
            "未知の確信度は unknown_strategy を使う");
}

// {
//   責務: [test_router_rejects_invalid_config: 不正な振り分け規則と文脈が拒否されることを検査する],
//   処理: [1: 空の規則、昇順でない上限、空の名前を拒否する] [2: 不正な文脈を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_router_rejects_invalid_config() {
    expect_invalid(
        [] {
            RouterConfig empty;
            ConfidenceRouter r(empty);
        },
        "規則が空");
    expect_invalid(
        [] {
            RouterConfig c = make_router_config();
            c.rules = {RouteRule{0.8, "deep"}, RouteRule{0.5, "fast"}};
            ConfidenceRouter r(c);
        },
        "上限が昇順でない");
    expect_invalid(
        [] {
            RouterConfig c = make_router_config();
            c.rules = {RouteRule{1.5, "deep"}};
            ConfidenceRouter r(c);
        },
        "上限が1を超える");
    expect_invalid(
        [] {
            RouterConfig c = make_router_config();
            c.unknown_strategy = "";
            ConfidenceRouter r(c);
        },
        "未知の確信度の名前が空");

    const ConfidenceRouter router(make_router_config());
    expect_invalid([&] { (void)router.plan(make_context(std::nan(""))); }, "確信度がNaN");
    expect_invalid([&] { (void)router.plan(make_context(1.5)); }, "確信度が範囲外");
    DecisionContext no_moves = make_context(0.1);
    no_moves.legal_move_count = 0;
    expect_invalid([&] { (void)router.plan(no_moves); }, "合法手が0");
}

// {
//   責務: [test_time_budget_falls_back_with_reserve: 時間予算を超えた主Strategyから、予約した時間で退避することを検査する],
//   処理: [1: 時間予算100・予約40で主を試す] [2: 主は60で止まり BudgetExceeded になる] [3: 退避は残り40で完了する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_time_budget_falls_back_with_reserve() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("deep", looping(&now, 10, 0)));
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 5, 0, 2U)));

    BudgetContract budget;
    budget.time_ms = 100;
    budget.fallback_reserve_ms = 40;
    const Decision decision = orchestrator.run(make_context(0.1), budget, {"deep", "fast"});

    require(decision.move_index == 2U, "退避先の手が採用される");
    require(decision.strategy == "fast", "退避先の名前が記録される");
    require(decision.used_fallback, "退避が使われたと記録される");
    require(decision.attempts.size() == 2, "試行は2件");
    require(decision.attempts[0].status == AttemptStatus::BudgetExceeded, "主は予算超過になる");
    require(decision.attempts[0].elapsed_ms == 60, "主は時間予算から予約を除いた60msで止まる");
}

// {
//   責務: [test_node_budget_falls_back_with_reserve: 計算量の上限と予約により、退避先が計算量を使えることを検査する],
//   処理: [1: 上限10・予約4で主を試す] [2: 主は6節点で止まる] [3: 退避は残り4で手を返す],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_node_budget_falls_back_with_reserve() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("deep", looping(&now, 0, 1)));
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 0, 0, 1U)));

    BudgetContract budget;
    budget.node_limit = 10;
    budget.fallback_reserve_nodes = 4;
    const Decision decision = orchestrator.run(make_context(0.1), budget, {"deep", "fast"});

    require(decision.move_index == 1U, "節点の予約の後で退避先が手を返す");
    require(decision.attempts[0].nodes_used == 6, "主は予約を除いた6節点で止まる");
    require(decision.total_nodes == 6, "全体の節点数は主の分だけ記録される（退避は0節点）");
}

// {
//   責務: [test_budget_exhaustion_without_reserve_gives_no_move: 予約が無ければ、主の超過後に退避できず手が無いことを検査する],
//   処理: [1: 上限10・予約なしで主を試す] [2: 主は超過する] [3: 退避は予算が尽きて呼ばれず、手は nullopt],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_budget_exhaustion_without_reserve_gives_no_move() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("deep", looping(&now, 0, 1)));
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 0, 0, 0U)));

    BudgetContract budget;
    budget.node_limit = 10;
    const Decision decision = orchestrator.run(make_context(0.1), budget, {"deep", "fast"});

    require(!decision.move_index.has_value(), "全て失敗したら手を返さない");
    require(decision.attempts.size() == 2, "試行は2件");
    require(decision.attempts[1].status == AttemptStatus::BudgetExceeded, "予算が尽きた退避先は呼ばれない");
    require(decision.attempts[1].nodes_used == 0, "予算が尽きた退避先は節点を使わない");
}

// {
//   責務: [test_result_after_budget_stop_is_not_adopted: 停止した後に返された手は採用しないことを検査する],
//   処理: [1: 時間予算30で30msかかる Strategy を試す] [2: 手は返すが採用されない],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_result_after_budget_stop_is_not_adopted() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("slow", instant(&now, 50, 0, 1U)));

    BudgetContract budget;
    budget.time_ms = 30;
    const Decision decision = orchestrator.run(make_context(0.9), budget, {"slow"});

    require(!decision.move_index.has_value(), "予算超過後の手は採用しない");
    require(decision.attempts[0].status == AttemptStatus::BudgetExceeded, "予算超過と記録される");
}

// {
//   責務: [test_cancellation_stops_every_attempt: キャンセル要求で全ての試行が止まり、手が無いことを検査する],
//   処理: [1: 主が途中でキャンセルを立てる] [2: 主は Cancelled になる] [3: 退避も Cancelled で呼ばれず手は nullopt],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_cancellation_stops_every_attempt() {
    std::int64_t now = 0;
    std::atomic<bool> cancel{false};
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(
        std::make_unique<ScriptedStrategy>("deep", [&cancel](const DecisionContext&, BudgetMeter&) {
            cancel.store(true);
            return StrategyResult{1U, std::nullopt};
        }));
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 0, 0, 2U)));

    BudgetContract budget;
    budget.cancel = &cancel;
    const Decision decision = orchestrator.run(make_context(0.1), budget, {"deep", "fast"});

    require(!decision.move_index.has_value(), "キャンセル後は手を返さない");
    require(decision.attempts[0].status == AttemptStatus::Cancelled, "主はキャンセルと記録される");
    require(decision.attempts[1].status == AttemptStatus::Cancelled, "退避もキャンセルで呼ばれない");
}

// {
//   責務: [test_context_limits_budget: 対局全体の残り時間が1手の予算より小さい時、その値で止まることを検査する],
//   処理: [1: 予算100・残り20で looping を試す] [2: 20msで BudgetExceeded になる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_context_limits_budget() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("deep", looping(&now, 10, 0)));

    DecisionContext ctx = make_context(0.1);
    ctx.remaining_time_ms = 20;
    BudgetContract budget;
    budget.time_ms = 100;
    const Decision decision = orchestrator.run(ctx, budget, {"deep"});

    require(decision.attempts[0].status == AttemptStatus::BudgetExceeded, "残り時間で止まる");
    require(decision.attempts[0].elapsed_ms == 20, "残り時間の20msで止まる");
}

// {
//   責務: [test_out_of_range_and_throw_fall_back: 範囲外の手と例外が失敗として退避に回ることを検査する],
//   処理: [1: 範囲外の手を返す主を試す] [2: 例外を投げる次を試す] [3: 3番目が手を返す],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_out_of_range_and_throw_fall_back() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>(
        "range", [](const DecisionContext&, BudgetMeter&) { return StrategyResult{9U, std::nullopt}; }));
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>(
        "throws", [](const DecisionContext&, BudgetMeter&) -> StrategyResult { throw std::runtime_error("boom"); }));
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("last", instant(&now, 0, 0, 0U, 0.7)));

    const Decision decision = orchestrator.run(make_context(0.1), BudgetContract{}, {"range", "throws", "last"});

    require(decision.strategy == "last" && decision.move_index == 0U, "3番目の手が採用される");
    require(decision.used_fallback, "退避として記録される");
    require(decision.attempts[0].status == AttemptStatus::Failed, "範囲外は失敗");
    require(decision.attempts[1].status == AttemptStatus::Failed && decision.attempts[1].detail == "boom",
            "例外は失敗として理由が残る");
    require(decision.confidence && *decision.confidence == 0.7, "採用した手の確信度が返る");
}

// {
//   責務: [test_switching_is_deterministic: 同じ文脈なら同じ Strategy が選ばれ、確信度で切り替わることを検査する],
//   処理: [1: 低い確信度と高い確信度でルータの先頭を比べる] [2: 同じ入力を2回実行して結果が同じか比べる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_switching_is_deterministic() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("deep", instant(&now, 1, 1, 0U, 0.2)));
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 1, 1, 1U, 0.9)));
    const ConfidenceRouter router(make_router_config());

    const DecisionContext low = make_context(0.1);
    const DecisionContext high = make_context(0.9);
    const Decision first = orchestrator.run(low, BudgetContract{}, router.plan(low));
    const Decision second = orchestrator.run(low, BudgetContract{}, router.plan(low));
    const Decision other = orchestrator.run(high, BudgetContract{}, router.plan(high));

    require(first.strategy == "deep" && second.strategy == "deep", "低い確信度は deep が選ばれる");
    require(first.move_index == second.move_index, "同じ入力は同じ手になる");
    require(other.strategy == "fast", "高い確信度は fast に切り替わる");
}

// {
//   責務: [test_invalid_run_inputs_are_rejected: 実行時の不正入力が拒否されることを検査する],
//   処理: [1: 空の試行順、未登録の名前、不正な予算を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_invalid_run_inputs_are_rejected() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 0, 0, 0U)));

    expect_invalid([&] { (void)orchestrator.run(make_context(0.1), BudgetContract{}, {}); }, "試行順が空");
    expect_invalid([&] { (void)orchestrator.run(make_context(0.1), BudgetContract{}, {"missing"}); }, "未登録の名前");

    BudgetContract negative;
    negative.time_ms = -1;
    expect_invalid([&] { (void)orchestrator.run(make_context(0.1), negative, {"fast"}); }, "負の時間予算");

    BudgetContract zero_nodes;
    zero_nodes.node_limit = 0;
    expect_invalid([&] { (void)orchestrator.run(make_context(0.1), zero_nodes, {"fast"}); }, "計算量0");

    BudgetContract big_reserve;
    big_reserve.time_ms = 10;
    big_reserve.fallback_reserve_ms = 11;
    expect_invalid([&] { (void)orchestrator.run(make_context(0.1), big_reserve, {"fast"}); }, "予約が予算を超える");

    DecisionContext bad_time = make_context(0.1);
    bad_time.remaining_time_ms = -5;
    expect_invalid([&] { (void)orchestrator.run(bad_time, BudgetContract{}, {"fast"}); }, "残り時間が負");
}

// {
//   責務: [test_registry_rejects_duplicates: 登録簿が空と同名の登録を拒否することを検査する],
//   処理: [1: null の登録を拒否する] [2: 同じ名前の再登録を拒否する] [3: 登録済みの判定を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_registry_rejects_duplicates() {
    std::int64_t now = 0;
    ComputeOrchestrator orchestrator([&now] { return now; });
    expect_invalid([&] { orchestrator.register_strategy(nullptr); }, "null の登録");
    orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 0, 0, 0U)));
    expect_invalid(
        [&] { orchestrator.register_strategy(std::make_unique<ScriptedStrategy>("fast", instant(&now, 0, 0, 0U))); },
        "同名の再登録");
    require(orchestrator.has("fast") && !orchestrator.has("deep"), "登録済みの判定が正しい");
}

// {
//   責務: [test_meter_clock_and_saturation: 時計が戻った時の経過と節点数の飽和を検査する],
//   処理: [1: 時計が開始より戻った時は経過0で、時間予算で止まらないことを確かめる] [2: 節点数が上限を超えないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_meter_clock_and_saturation() {
    std::int64_t now = 100;
    BudgetContract budget;
    budget.time_ms = 10;
    BudgetMeter meter(budget, [&now] { return now; });
    now = 50;
    require(meter.elapsed_ms() == 0, "時計が戻ったら経過は0");
    require(meter.reason() == StopReason::None, "時計が戻っても時間予算では止まらない");

    now = 111;
    require(meter.reason() == StopReason::TimeExceeded, "経過が予算以上なら時間で止まる");

    BudgetMeter counter(BudgetContract{}, [] { return std::int64_t{0}; });
    counter.add_nodes(std::numeric_limits<std::uint64_t>::max());
    counter.add_nodes(5);
    require(counter.nodes_used() == std::numeric_limits<std::uint64_t>::max(), "節点数は飽和する");
}

// {
//   責務: [test_steady_clock_is_monotonic: 実行環境の時計が0以上で単調に進むことを検査する],
//   処理: [1: 2回読んで後の値が前以上か確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_steady_clock_is_monotonic() {
    const MillisecondClock clock = kadoka::decision_router::make_steady_clock();
    const std::int64_t first = clock();
    const std::int64_t second = clock();
    require(first >= 0 && second >= first, "実時計は0以上で単調");
}

} // namespace

// {
//   責務: [main: 決定ルータの試験を順に実行し、失敗があれば非0で終わる],
//   処理: [1: 各試験を実行する] [2: 失敗を標準エラーへ出す],
//   引数: [なし],
//   戻り値: [0: 全て成功] [1: 失敗あり],
//   副作用: [標準出力と標準エラーへ書く],
//   エラー: [試験の失敗はstderrへ出して1を返す]
// }
int main() {
    try {
        test_router_selects_by_confidence();
        test_router_rejects_invalid_config();
        test_time_budget_falls_back_with_reserve();
        test_node_budget_falls_back_with_reserve();
        test_budget_exhaustion_without_reserve_gives_no_move();
        test_result_after_budget_stop_is_not_adopted();
        test_cancellation_stops_every_attempt();
        test_context_limits_budget();
        test_out_of_range_and_throw_fall_back();
        test_switching_is_deterministic();
        test_invalid_run_inputs_are_rejected();
        test_registry_rejects_duplicates();
        test_meter_clock_and_saturation();
        test_steady_clock_is_monotonic();
    } catch (const std::exception& error) {
        std::cerr << "decision_router_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "decision_router_test passed\n";
    return 0;
}
