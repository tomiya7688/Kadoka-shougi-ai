#include "kadoka/hybrid/adaptive_stop.hpp"
#include "kadoka/runtime/match_clock.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::hybrid;
using kadoka::shogi::Move;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::Square;
using ms = std::chrono::milliseconds;

const kadoka::confidence::DefaultConfidenceScorer kScorer;

/*
{
  "責務": {"require": "条件が偽なら失敗させる"},
  "処理": ["条件が偽なら失敗させる"],
  "引数": {"condition": "条件", "message": "理由"},
  "戻り値": [],
  "エラー": {"std::runtime_error": "条件が偽"}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {"require_invalid": "invalid_argument が投げられることを確かめる"},
  "処理": ["invalid_argument が投げられることを確かめる"],
  "引数": {"action": "実行する処理", "message": "理由"},
  "戻り値": [],
  "エラー": {"std::runtime_error": "例外が出ない"}
}
*/
template <typename Action> void require_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {"observe": "試験用の観測を作る"},
  "処理": ["試験用の観測を作る"],
  "引数": {"depth": "深さ", "file": "最善手の移動先の筋", "score": "評価値", "second": "次善手の評価値"},
  "戻り値": {"observation": "観測"}
}
*/
IterationObservation observe(const unsigned depth, const int file = 1, const int score = 0, const int second = -900) {
    IterationObservation observation;
    observation.depth = depth;
    observation.nodes = 1000ULL * depth;
    observation.elapsed = ms(depth);
    observation.best_move = Move{};
    observation.best_move.to = Square{static_cast<std::uint8_t>(file), 5};
    observation.score_cp = score;
    observation.second_score_cp = second;
    return observation;
}

/*
{
  "責務": {"policy": "低いconfidence閾値の試験用方針を作る"},
  "処理": ["低いconfidence閾値の試験用方針を作る"],
  "引数": {"mode": "停止モード"},
  "戻り値": {"policy": "方針"}
}
*/
AdaptiveSearchPolicy policy(const SearchStopMode mode) {
    AdaptiveSearchPolicy value;
    value.mode = mode;
    value.convergence = ConvergenceConfig{0.4, 30, 3};
    if (mode == SearchStopMode::Time)
        value.time_limit = ms(1000);
    return value;
}

/*
{
  "責務": {"test_defaults_and_limits": "既定値と方針・制限の検査を確かめる"},
  "処理": ["既定値と方針・制限の検査を確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": {"std::runtime_error": "期待と異なる"}
}
*/
void test_defaults_and_limits() {
    require(AdaptiveSearchPolicy{}.mode == SearchStopMode::Full, "default is inf");
    const auto full = resolve_limits({});
    require(!full.time_limit && !full.node_limit && !full.depth_limit, "inf has no limits");
    require_invalid([] { (void)resolve_limits({}, SearchLimits{ms(10), {}, {}}); }, "inf rejects time");
    require_invalid([] { (void)resolve_limits({}, SearchLimits{{}, 10, {}}); }, "inf rejects nodes");
    require_invalid([] { (void)resolve_limits({}, SearchLimits{{}, {}, 3}); }, "inf rejects depth");

    auto time = policy(SearchStopMode::Time);
    time.time_limit.reset();
    require_invalid([&] { validate(time); }, "time needs limit");
    time.time_limit = ms(0);
    require_invalid([&] { validate(time); }, "time needs positive limit");
    auto con = policy(SearchStopMode::Convergence);
    require_invalid([&] { (void)resolve_limits(con, SearchLimits{ms(10), {}, {}}); }, "con rejects clock time");
    con.time_limit = ms(10);
    require_invalid([&] { validate(con); }, "con rejects time_limit");
}

/*
{
  "責務": {"test_convergence": "conが連続安定でのみ停止し、infは停止しないことを確かめる"},
  "処理": ["conが連続安定でのみ停止し、infは停止しないことを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": {"std::runtime_error": "期待と異なる"}
}
*/
void test_convergence() {
    AdaptiveStopController con(policy(SearchStopMode::Convergence), kScorer);
    require(!con.on_iteration(observe(1)) && !con.on_iteration(observe(2)) && !con.on_iteration(observe(3)),
            "needs three stable comparisons");
    require(!con.on_iteration(observe(4, 2)) && con.diagnostics().stable_count == 0, "move change resets");
    require(!con.on_iteration(observe(5, 2)) && !con.on_iteration(observe(6, 2, 100)), "score jump resets");
    require(con.diagnostics().stable_count == 0, "count reset by delta");
    require(!con.on_iteration(observe(7, 2, 100)) && !con.on_iteration(observe(8, 2, 100)), "still counting");
    require(con.on_iteration(observe(9, 2, 100)) == StopReason::Converged, "converged on third");
    require(con.diagnostics().stop_reason == StopReason::Converged && con.diagnostics().stable_count == 3,
            "diagnostics match");
    require_invalid([&] { con.on_iteration(observe(9)); }, "depth must increase");

    AdaptiveStopController full(policy(SearchStopMode::Full), kScorer);
    for (unsigned depth = 1; depth <= 200; ++depth)
        require(!full.on_iteration(observe(depth)) && !full.poll(ms(1000000000), 1ULL << 60), "inf never stops");
    require(full.diagnostics().stable_count >= 3 && *full.diagnostics().final_confidence >= 0.4,
            "inf was converged and confident");
    auto last = observe(201);
    last.tree_exhausted = true;
    require(full.on_iteration(last) == StopReason::TreeExhausted, "inf stops when tree is read out");

    AdaptiveStopController cancelled(policy(SearchStopMode::Full), kScorer);
    cancelled.cancel();
    require(cancelled.poll(ms(0), 0) == StopReason::Cancelled, "cancel is honored");
}

/*
{
  "責務": {"test_confidence": "不一致と候補差がconfidenceと早期終了へ反映されることを確かめる"},
  "処理": ["不一致と候補差がconfidenceと早期終了へ反映されることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": {"std::runtime_error": "期待と異なる"}
}
*/
void test_confidence() {
    auto calm = observe(5);
    calm.evaluation = HybridScore{};
    calm.evaluation->disagreement = 0.0;
    auto disputed = calm;
    disputed.evaluation->disagreement = 0.9;
    require(kScorer.score(make_confidence_inputs(disputed)).confidence <
                kScorer.score(make_confidence_inputs(calm)).confidence,
            "disagreement lowers confidence");
    require(!make_confidence_inputs(calm).search_time_ms, "wall time is not evidence");
    require(make_confidence_inputs(observe(1, 1, 0, 50)).candidate_gap_cp == 0.0, "negative gap clamps");

    auto strict = policy(SearchStopMode::Convergence);
    strict.convergence.min_confidence = 0.55;
    AdaptiveStopController wide(strict, kScorer);
    AdaptiveStopController narrow(strict, kScorer);
    for (unsigned depth = 6; depth <= 9; ++depth) {
        wide.on_iteration(observe(depth, 1, 0, -900));
        narrow.on_iteration(observe(depth, 1, 0, 0));
    }
    require(wide.diagnostics().stop_reason == StopReason::Converged, "wide gap stops early");
    require(!narrow.diagnostics().stop_reason, "narrow gap keeps searching");
}

/*
{
  "責務": {"test_time": "時間上限の手前の停止、早期終了、MatchClockとの整合を確かめる"},
  "処理": ["時間上限の手前の停止、早期終了、MatchClockとの整合を確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": {"std::runtime_error": "期待と異なる"}
}
*/
void test_time() {
    AdaptiveStopController timed(policy(SearchStopMode::Time), kScorer);
    require(!timed.poll(ms(949), 1), "continues before margin");
    require(timed.poll(ms(950), 2) == StopReason::TimeLimit, "stops before the limit");
    require(timed.diagnostics().elapsed == ms(950), "time diagnostics");

    AdaptiveStopController early(policy(SearchStopMode::Time), kScorer);
    for (unsigned depth = 1; depth <= 4; ++depth)
        early.on_iteration(observe(depth));
    require(early.diagnostics().stop_reason == StopReason::Converged, "confident search stops early");

    kadoka::shogi::runtime::MatchClock clock(kadoka::shogi::runtime::PlayerTimeControl{ms(0), ms(200)}, std::nullopt);
    clock.begin_turn(kadoka::shogi::Color::Black);
    const auto external = clock.effective_search_limits(kadoka::shogi::Color::Black, {});
    AdaptiveStopController clocked(policy(SearchStopMode::Time), kScorer, external);
    require(clocked.limits().time_limit == ms(200), "clock budget wins when smaller");
    require(clocked.poll(ms(150), 1) == StopReason::TimeLimit, "clock deadline honored");

    AdaptiveStopController depth_capped(policy(SearchStopMode::Time), kScorer, SearchLimits{{}, {}, 1});
    require(depth_capped.on_iteration(observe(1)) == StopReason::DepthLimit, "depth limit reason");
    AdaptiveStopController node_capped(policy(SearchStopMode::Time), kScorer, SearchLimits{{}, 10, {}});
    require(node_capped.poll(ms(0), 10) == StopReason::NodeLimit, "node limit reason");

    const auto info = to_info_string(timed.diagnostics());
    require(info.find("stop_mode=time stop_reason=time_limit") == 0, "info string");
    require(info.find("learned_cp=none") != std::string::npos, "missing values are explicit");
}

} // namespace

/*
{
  "責務": {"main": "全試験を実行する"},
  "処理": ["全試験を実行する"],
  "引数": {},
  "戻り値": {"code": "成功は0、失敗は1"}
}
*/
int main() {
    try {
        test_defaults_and_limits();
        test_convergence();
        test_confidence();
        test_time();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
