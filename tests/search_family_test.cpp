/* {
  "責務": {"search_family_test": "探索ファミリの共通設定・停止条件・反復実行と不正入力を検証する"},
  "依存": ["kadoka_shogi_search_family"]
}
*/

#include "kadoka/search_family/search_family.hpp"

#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::search_family::beam_top_indices;
using kadoka::search_family::decide_stop;
using kadoka::search_family::family_name;
using kadoka::search_family::FamilyConfig;
using kadoka::search_family::Progress;
using kadoka::search_family::run_until_stop;
using kadoka::search_family::SearchFamily;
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

/* {
  "責務": {"test_beam_top_indices": "Beam の幅制御が評価の高い順・同点は位置順・不正入力の拒否を満たすか確かめる"},
  "処理": ["1: 幅より候補が多い時に上位だけ残ることを確かめる", "2: 同点が位置の小さい順になることを確かめる", "3: 幅が候補より多い時と候補が空の時を確かめる", "4: 幅0・NaN・無限大を拒否することを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_beam_top_indices() {
    const std::vector<std::size_t> top2 = beam_top_indices({1.0, 3.0, 2.0, 3.0}, 2);
    require(top2 == std::vector<std::size_t>({1, 3}), "beam must keep the highest scores, ties by lower index first");

    const std::vector<std::size_t> all = beam_top_indices({1.0, 3.0, 2.0, 3.0}, 10);
    require(all == std::vector<std::size_t>({1, 3, 2, 0}), "width above candidate count must keep all candidates in order");

    require(beam_top_indices({}, 3).empty(), "empty candidates must give an empty beam");

    expect_invalid([] { (void)beam_top_indices({1.0}, 0); }, "beam width 0 must be rejected");
    expect_invalid([] { (void)beam_top_indices({1.0, std::numeric_limits<double>::quiet_NaN()}, 1); },
                   "NaN score must be rejected");
    expect_invalid([] { (void)beam_top_indices({std::numeric_limits<double>::infinity()}, 1); },
                   "infinite score must be rejected");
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
        test_beam_top_indices();
    } catch (const std::exception& error) {
        std::cerr << "search_family_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "search_family_test passed\n";
    return 0;
}
