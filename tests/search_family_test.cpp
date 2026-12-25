/* {
  "責務": {"search_family_test": "探索ファミリの共通設定・停止条件・反復実行と不正入力を検証する"},
  "依存": ["kadoka_shogi_search_family"]
}
*/

#include "kadoka/search_family/search_family.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using kadoka::search_family::decide_stop;
using kadoka::search_family::family_name;
using kadoka::search_family::FamilyConfig;
using kadoka::search_family::Progress;
using kadoka::search_family::run_until_stop;
using kadoka::search_family::SearchFamily;
using kadoka::search_family::stop_reason_name;
using kadoka::search_family::StopReason;
using kadoka::search_family::validate_config;
using kadoka::search_family::visit_share_confidence;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待条件が偽"}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_invalid": "関数が invalid_argument を投げることを確かめる"},
  "処理": ["1: 関数を実行する", "2: invalid_argument なら成功とする", "3: 投げなければ失敗とする"],
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "invalid_argument が投げられなかった"}
}
*/
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

/* {
  "責務": {"test_family_names": "4つの探索ファミリの識別名と未知の値の拒否を確かめる"},
  "処理": ["1: 4つの名前を確かめる", "2: 未知の列挙値を拒否するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_family_names() {
    require(family_name(SearchFamily::AlphaBeta) == "alpha_beta", "alpha-beta name");
    require(family_name(SearchFamily::Mcts) == "mcts", "mcts name");
    require(family_name(SearchFamily::Expectimax) == "expectimax", "expectimax name");
    require(family_name(SearchFamily::Beam) == "beam", "beam name");
    expect_invalid([] { (void)family_name(static_cast<SearchFamily>(99)); }, "unknown family must be rejected");
}

/* {
  "責務": {"test_config_validation": "設定の不正値（予算0、深さ0、信頼度の範囲外・非有限）が拒否されることを確かめる"},
  "処理": ["1: 正しい設定が通ることを確かめる", "2: 不正な設定が拒否されることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_config_validation() {
    FamilyConfig valid;
    valid.max_nodes = 10;
    valid.max_depth = 3;
    valid.min_confidence = 0.5;
    validate_config(valid);

    FamilyConfig zero_budget = valid;
    zero_budget.max_nodes = 0;
    expect_invalid([&] { validate_config(zero_budget); }, "max_nodes 0 must be rejected");

    FamilyConfig zero_depth = valid;
    zero_depth.max_depth = 0;
    expect_invalid([&] { validate_config(zero_depth); }, "max_depth 0 must be rejected");

    FamilyConfig nan_confidence = valid;
    nan_confidence.min_confidence = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { validate_config(nan_confidence); }, "NaN min_confidence must be rejected");

    FamilyConfig over_confidence = valid;
    over_confidence.min_confidence = 1.5;
    expect_invalid([&] { validate_config(over_confidence); }, "min_confidence above 1 must be rejected");

    FamilyConfig unknown_family = valid;
    unknown_family.family = static_cast<SearchFamily>(99);
    expect_invalid([&] { validate_config(unknown_family); }, "unknown family must be rejected");
}

/* {
  "責務": {"test_decide_stop_priority": "予算・深さ・信頼度の判定と、予算を最優先することを確かめる"},
  "処理": ["1: 何も達していなければ Continue", "2: 予算に達すれば NodeBudgetExhausted", "3: 深さに達すれば DepthLimitReached", "4: 信頼度に達すれば ConfidenceReached", "5: 複数達したら予算を優先する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_decide_stop_priority() {
    FamilyConfig config;
    config.max_nodes = 100;
    config.max_depth = 4;
    config.min_confidence = 0.9;

    Progress progress;
    progress.nodes_used = 10;
    progress.depth_reached = 1;
    progress.confidence = 0.1;
    require(decide_stop(config, progress) == StopReason::Continue, "nothing reached must continue");

    Progress budget = progress;
    budget.nodes_used = 100;
    require(decide_stop(config, budget) == StopReason::NodeBudgetExhausted, "budget must stop at max_nodes");

    Progress depth = progress;
    depth.depth_reached = 4;
    require(decide_stop(config, depth) == StopReason::DepthLimitReached, "depth must stop at max_depth");

    Progress confidence = progress;
    confidence.confidence = 0.9;
    require(decide_stop(config, confidence) == StopReason::ConfidenceReached, "confidence must stop at threshold");

    Progress all = budget;
    all.depth_reached = 4;
    all.confidence = 1.0;
    require(decide_stop(config, all) == StopReason::NodeBudgetExhausted, "budget must take priority");

    FamilyConfig no_optional;
    no_optional.max_nodes = 100;
    require(decide_stop(no_optional, depth) == StopReason::Continue, "unset depth and confidence must not stop");
}

/* {
  "責務": {"test_time_limit": "経過時間の上限で止まること、時間が他の条件より後に判定されること、不正な時間を拒否することを確かめる"},
  "処理": ["1: 時間の上限に達すれば TimeLimitReached を返す", "2: 時間の上限未満なら Continue を返す", "3: ノード数の予算が先なら予算を返す", "4: 0ms・負の時間・負の経過を拒否する", "5: 時間の上限が無ければ時間では止めない", "6: 時間が減る step を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致", "invalid_argument": "期待どおり拒否されない"}
}
*/
void test_time_limit() {
    FamilyConfig config;
    config.max_nodes = 100;
    config.max_time = std::chrono::milliseconds(50);

    Progress progress;
    progress.nodes_used = 10;
    progress.elapsed = std::chrono::milliseconds(49);
    require(decide_stop(config, progress) == StopReason::Continue, "elapsed below max_time must continue");

    progress.elapsed = std::chrono::milliseconds(50);
    require(decide_stop(config, progress) == StopReason::TimeLimitReached, "elapsed at max_time must stop");
    require(stop_reason_name(StopReason::TimeLimitReached) == "time_limit_reached", "time limit name must match");

    Progress budget = progress;
    budget.nodes_used = 100;
    require(decide_stop(config, budget) == StopReason::NodeBudgetExhausted, "budget must take priority over time");

    FamilyConfig no_time = config;
    no_time.max_time.reset();
    require(decide_stop(no_time, progress) == StopReason::Continue, "unset max_time must not stop by time");

    FamilyConfig zero_time = config;
    zero_time.max_time = std::chrono::milliseconds(0);
    expect_invalid([&] { validate_config(zero_time); }, "max_time of 0 ms must be rejected");

    Progress negative = progress;
    negative.elapsed = std::chrono::milliseconds(-1);
    expect_invalid([&] { (void)decide_stop(config, negative); }, "negative elapsed must be rejected");

    expect_invalid(
        [&] {
            (void)run_until_stop(config, [](std::uint64_t iteration) {
                Progress next;
                next.nodes_used = (iteration + 1) * 10;
                next.elapsed = std::chrono::milliseconds(iteration == 0 ? 20 : 10);
                return next;
            });
        },
        "decreasing elapsed must be rejected");
}

/* {
  "責務": {"test_visit_share_confidence": "訪問割合の信頼度を計算し、不正な入力を拒否することを確かめる"},
  "処理": ["1: 3/4 が 0.75 になるか確かめる", "2: 合計0と最善が合計超過を拒否するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_visit_share_confidence() {
    require(visit_share_confidence(3, 4) == 0.75, "visit share must be best / total");
    require(visit_share_confidence(0, 5) == 0.0, "zero best visits must give 0");
    expect_invalid([] { (void)visit_share_confidence(1, 0); }, "zero total visits must be rejected");
    expect_invalid([] { (void)visit_share_confidence(5, 4); }, "best above total must be rejected");
}

/* {
  "責務": {"test_run_until_stop_budget": "計算予算で止まり、同じ設定なら探索ファミリによらず同じ反復回数になることを確かめる"},
  "処理": ["1: 1反復で10ノードずつ使う step を用意する", "2: 4つの探索ファミリで同じ設定を回す", "3: 予算到達で止まり反復回数が同じか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_run_until_stop_budget() {
    const auto step = [](std::uint64_t iteration) {
        Progress progress;
        progress.nodes_used = (iteration + 1) * 10;
        progress.depth_reached = static_cast<std::uint32_t>(iteration + 1);
        return progress;
    };
    const SearchFamily families[] = {SearchFamily::AlphaBeta, SearchFamily::Mcts, SearchFamily::Expectimax,
                                     SearchFamily::Beam};
    for (const SearchFamily family : families) {
        FamilyConfig config;
        config.family = family;
        config.max_nodes = 35;
        const auto result = run_until_stop(config, step);
        require(result.reason == StopReason::NodeBudgetExhausted, "budget must stop the search");
        require(result.iterations == 4, "budget 35 with 10 nodes per step must stop after 4 steps");
        require(result.progress.nodes_used == 40, "last step may overshoot the budget");
    }
}

/* {
  "責務": {"test_run_until_stop_confidence": "MCTS の訪問割合を信頼度として、閾値で止まることを確かめる"},
  "処理": ["1: 最善の子の訪問を毎回増やす step を用意する", "2: 信頼度の閾値で止まるか確かめる", "3: 止まった時の信頼度が閾値以上か確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_run_until_stop_confidence() {
    FamilyConfig config;
    config.family = SearchFamily::Mcts;
    config.max_nodes = 1000;
    config.min_confidence = 0.8;
    std::uint64_t best = 0;
    std::uint64_t total = 0;
    /* 1反復目は割合 0.5、以後は 9 / 10 ずつ加えるため、4反復目で 32 / 40 = 0.8 になる */
    const auto step = [&](std::uint64_t iteration) {
        best += iteration == 0 ? 5 : 9;
        total += 10;
        Progress progress;
        progress.nodes_used = total;
        progress.depth_reached = 1;
        progress.confidence = visit_share_confidence(best, total);
        return progress;
    };
    const auto result = run_until_stop(config, step);
    require(result.reason == StopReason::ConfidenceReached, "confidence threshold must stop the search");
    require(result.iterations == 4, "confidence 0.8 must be reached after 4 steps");
    require(result.progress.confidence >= 0.8, "stopped confidence must reach the threshold");
}

/* {
  "責務": {"test_run_until_stop_depth": "αβ 系の深さ上限で止まることを確かめる"},
  "処理": ["1: 深さを1ずつ増やす step を用意する", "2: 深さ上限で止まるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_run_until_stop_depth() {
    FamilyConfig config;
    config.family = SearchFamily::AlphaBeta;
    config.max_nodes = 1000000;
    config.max_depth = 3;
    const auto step = [](std::uint64_t iteration) {
        Progress progress;
        progress.nodes_used = (iteration + 1) * 7;
        progress.depth_reached = static_cast<std::uint32_t>(iteration + 1);
        return progress;
    };
    const auto result = run_until_stop(config, step);
    require(result.reason == StopReason::DepthLimitReached, "depth limit must stop the search");
    require(result.progress.depth_reached == 3, "search must stop at max_depth");
}

/* {
  "責務": {"test_run_until_stop_rejects_stuck_step": "ノード数が増えない step と深さが減る step を拒否することを確かめる"},
  "処理": ["1: 進まない step が拒否されるか確かめる", "2: 深さが減る step が拒否されるか確かめる", "3: 空の step が拒否されるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_run_until_stop_rejects_bad_steps() {
    FamilyConfig config;
    config.max_nodes = 100;
    expect_invalid([&] { (void)run_until_stop(config, [](std::uint64_t) { return Progress{}; }); },
                   "step that does not increase nodes must be rejected");

    expect_invalid(
        [&] {
            (void)run_until_stop(config, [](std::uint64_t iteration) {
                Progress progress;
                progress.nodes_used = (iteration + 1) * 10;
                progress.depth_reached = iteration == 0 ? 3 : 1;
                return progress;
            });
        },
        "decreasing depth must be rejected");

    expect_invalid([&] { (void)run_until_stop(config, nullptr); }, "empty step must be rejected");
}

} // namespace

int main() {
    try {
        test_family_names();
        test_config_validation();
        test_decide_stop_priority();
        test_visit_share_confidence();
        test_run_until_stop_budget();
        test_run_until_stop_confidence();
        test_run_until_stop_depth();
        test_run_until_stop_rejects_bad_steps();
        test_time_limit();
    } catch (const std::exception& error) {
        std::cerr << "search_family_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "search_family_test passed\n";
    return 0;
}
