#include "kadoka/search_extension/search_extension_policy.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::search_extension::BranchAction;
using kadoka::search_extension::BranchDecision;
using kadoka::search_extension::BudgetResult;
using kadoka::search_extension::check_node_budget;
using kadoka::search_extension::child_depth;
using kadoka::search_extension::decide_branch;
using kadoka::search_extension::ExtensionPolicyConfig;
using kadoka::search_extension::validate_config;

/* {
  "責務": "期待条件が偽なら、失敗理由を添えて runtime_error を送出する（Releaseでも検証する）",
  "処理": [ "1: 条件が偽なら例外を送出する" ],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "関数が invalid_argument を送出することを確かめる",
  "処理": [ "1: 関数を呼び、invalid_argument が出ることを確かめる" ],
  "引数": { "action": "呼び出す処理", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "送出されなければ std::runtime_error"
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "最善手に近く葉に近い枝が延長され、明らかに悪く深さに余裕がある枝が削減されることを確かめる",
  "処理": [ "1: 境界の前後で種類と増減が規則どおりかを確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "規則と違えば runtime_error"
} */
void test_decide_branch_boundaries() {
    const ExtensionPolicyConfig config{};

    // 延長: スコア差 0..50 かつ残り深さ 0..1。
    const BranchDecision best = decide_branch(config, 0, 1);
    require(best.action == BranchAction::kExtend && best.delta == 1, "best move at depth 1 must extend");
    const BranchDecision edge = decide_branch(config, 50, 0);
    require(edge.action == BranchAction::kExtend && edge.delta == 1, "gap 50 at depth 0 must extend");
    require(decide_branch(config, 51, 1).action == BranchAction::kNormal, "gap 51 must not extend");
    require(decide_branch(config, 0, 2).action == BranchAction::kNormal, "depth 2 must not extend");

    // 削減: スコア差 300 以上かつ残り深さ 3 以上。
    const BranchDecision bad = decide_branch(config, 300, 3);
    require(bad.action == BranchAction::kReduce && bad.delta == -1, "gap 300 at depth 3 must reduce");
    require(decide_branch(config, 299, 3).action == BranchAction::kNormal, "gap 299 must not reduce");
    require(decide_branch(config, 300, 2).action == BranchAction::kNormal, "depth 2 must not reduce");
    const BranchDecision far = decide_branch(config, 1000, 10);
    require(far.action == BranchAction::kReduce && far.delta == -1, "large gap must reduce");
}

/* {
  "責務": "延長量・削減量の設定が判定の増減に反映されることを確かめる",
  "処理": [ "1: 延長量 2 と削減量 2 の設定で増減が設定どおりになるかを確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "設定どおりでなければ runtime_error"
} */
void test_amounts_follow_config() {
    ExtensionPolicyConfig config{};
    config.extension_amount = 2;
    config.reduction_amount = 2;
    require(decide_branch(config, 0, 0).delta == 2, "extension amount must be applied");
    require(decide_branch(config, 500, 5).delta == -2, "reduction amount must be applied");

    // 延長量 0 にすると延長は起きない。
    config.extension_amount = 0;
    require(decide_branch(config, 0, 0).action == BranchAction::kNormal,
            "zero extension amount must disable extension");
}

/* {
  "責務": "不正な入力と不正な設定が例外になることを確かめる",
  "処理": [ "1: 負の入力と規則違反の設定を与え、invalid_argument になることを確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "例外にならなければ runtime_error"
} */
void test_invalid_inputs() {
    const ExtensionPolicyConfig config{};
    expect_invalid([&] { decide_branch(config, -1, 1); }, "negative score gap must be rejected");
    expect_invalid([&] { decide_branch(config, 0, -1); }, "negative remaining depth must be rejected");
    expect_invalid([&] { child_depth(-1, 0); }, "negative parent depth must be rejected");

    ExtensionPolicyConfig overlap{};
    overlap.reduce_gap_min = overlap.extend_gap_max;
    expect_invalid([&] { validate_config(overlap); }, "overlapping thresholds must be rejected");

    ExtensionPolicyConfig shallow{};
    shallow.reduce_depth_min = 0;
    expect_invalid([&] { validate_config(shallow); }, "reduce_depth_min 0 must be rejected");

    ExtensionPolicyConfig over{};
    over.extension_amount = over.max_extension + 1;
    expect_invalid([&] { validate_config(over); }, "extension_amount above max must be rejected");

    ExtensionPolicyConfig negative{};
    negative.reduction_amount = -1;
    expect_invalid([&] { validate_config(negative); }, "negative reduction amount must be rejected");

    ExtensionPolicyConfig net{};
    net.max_net_increase = -1;
    expect_invalid([&] { validate_config(net); }, "negative net limit must be rejected");
}

/* {
  "責務": "親の残り深さと増減から子の深さが増減の規則どおりに決まり、0未満にならないことを確かめる",
  "処理": [ "1: 延長・通常・削減の各場合と、0への丸めを確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "規則と違えば runtime_error"
} */
void test_child_depth() {
    require(child_depth(3, 1) == 3, "extension must keep depth one more than a normal step");
    require(child_depth(3, 0) == 2, "normal step must reduce depth by one");
    require(child_depth(3, -1) == 1, "reduction must reduce depth by two");
    require(child_depth(0, 0) == 0, "leaf parent must clamp to zero");
    require(child_depth(1, -2) == 0, "negative result must clamp to zero");
}

/* {
  "責務": "1ノードの子の合計と上下限の検査が期待どおりに判定することを確かめる",
  "処理": [ "1: 合計が上限内・超過・上下限の外・符号の不整合を確かめる" ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "判定が期待と違えば runtime_error"
} */
void test_node_budget() {
    const ExtensionPolicyConfig config{};

    // 延長1つ（合計1）は既定の上限 max_net_increase=1 以内。
    const std::array<BranchDecision, 1> one_extension{BranchDecision{BranchAction::kExtend, 1}};
    const BudgetResult ok = check_node_budget(config, one_extension);
    require(ok.within_budget && ok.net_delta == 1, "single extension must be within budget");

    // 延長2つ（合計2）は上限1を超えるので範囲外。
    const std::array<BranchDecision, 2> two_extensions{BranchDecision{BranchAction::kExtend, 1},
                                                       BranchDecision{BranchAction::kExtend, 1}};
    const BudgetResult over = check_node_budget(config, two_extensions);
    require(!over.within_budget && over.net_delta == 2, "net increase above limit must be rejected");

    // 延長1つと削減1つは合計0で範囲内。
    const std::array<BranchDecision, 2> balanced{BranchDecision{BranchAction::kExtend, 1},
                                                 BranchDecision{BranchAction::kReduce, -1}};
    require(check_node_budget(config, balanced).within_budget, "balanced decisions must be within budget");

    // 1枝の増減が上限 max_extension（2）を超えると範囲外。
    const std::array<BranchDecision, 1> too_large{BranchDecision{BranchAction::kExtend, 3}};
    require(!check_node_budget(config, too_large).within_budget, "extension above max must be rejected");

    // 1枝の削減が上限 max_reduction（2）を下回ると範囲外。
    const std::array<BranchDecision, 1> too_small{BranchDecision{BranchAction::kReduce, -3}};
    require(!check_node_budget(config, too_small).within_budget, "reduction above max must be rejected");

    // 種類と増減の符号が合わなければ例外。
    const std::array<BranchDecision, 1> mismatch{BranchDecision{BranchAction::kExtend, -1}};
    expect_invalid([&] { check_node_budget(config, mismatch); }, "action must match delta sign");

    // 空のノードは合計0で範囲内。
    const std::array<BranchDecision, 0> none{};
    require(check_node_budget(config, none).within_budget, "empty node must be within budget");
}

} // namespace

int main() {
    try {
        test_decide_branch_boundaries();
        test_amounts_follow_config();
        test_invalid_inputs();
        test_child_depth();
        test_node_budget();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
