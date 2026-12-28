#include "kadoka/pure_successor_features/successor_features.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pure_successor_features::action_disagreement_rate;
using kadoka::pure_successor_features::choose_actions;
using kadoka::pure_successor_features::evaluate_transfer;
using kadoka::pure_successor_features::FeatureSchema;
using kadoka::pure_successor_features::FeatureVector;
using kadoka::pure_successor_features::GpiChoice;
using kadoka::pure_successor_features::select_gpi_action;
using kadoka::pure_successor_features::StateFeatures;
using kadoka::pure_successor_features::task_value;
using kadoka::pure_successor_features::transfer_task_weight;
using kadoka::pure_successor_features::TransferReport;
using kadoka::pure_successor_features::update_successor_feature;
using kadoka::pure_successor_features::update_task_weight;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [expect_invalid: 関数が invalid_argument を送出することを確認する],
//   処理: [1: 関数を呼び、invalid_argument が出ることを確かめる] [2: 出なければ失敗とする],
//   引数: [name: 試験名] [call: 呼び出す処理],
//   戻り値: [],
//   エラー: [例外が出ない、または別の例外なら runtime_error]
// }
void expect_invalid(const std::string& name, const std::function<void()>& call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(name + " は invalid_argument を送出しませんでした");
}

// {
//   責務: [near: 浮動小数の比較を許容差つきで行う（試験用）],
//   処理: [1: 差の絶対値が許容差以下か判定する],
//   引数: [actual: 実測値] [expected: 期待値],
//   戻り値: [許容差 1e-12 以内なら true],
//   エラー: []
// }
bool near(const double actual, const double expected) {
    // 試験の内積は整数または小数の厳密な値なので、許容差は丸め誤差の確認だけに使う。
    return std::fabs(actual - expected) <= 1e-12;
}

// {
//   責務: [test_task_value: 内積が課題ごとの価値になり、入力の検査が働くことを確認する],
//   処理: [1: 既知の内積を確かめる] [2: 不正な入力を拒否することを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [不一致なら runtime_error]
// }
void test_task_value() {
    require(near(task_value({3.0, 4.0}, {2.0, -1.0}), 2.0), "内積 (2,-1)·(3,4) は 2 のはず");
    require(near(task_value({1.0, 0.0, 0.0}, {0.5, 9.0, 9.0}), 0.5), "単位ベクトルとの内積は該当成分のはず");
    // 重みを変えると同じ後継特徴量から別の価値が出る（style や risk の重みに相当）。
    require(near(task_value({1.0, 2.0}, {1.0, 0.0}), 1.0), "重み (1,0) の価値は 1 のはず");
    require(near(task_value({1.0, 2.0}, {0.0, 1.0}), 2.0), "重み (0,1) の価値は 2 のはず");

    expect_invalid("空の ψ", [] { task_value({}, {1.0}); });
    expect_invalid("空の w", [] { task_value({1.0}, {}); });
    expect_invalid("次元不一致", [] { task_value({1.0, 2.0}, {1.0}); });
    expect_invalid("NaN", [] { task_value({std::numeric_limits<double>::quiet_NaN()}, {1.0}); });
    expect_invalid("無限大の重み", [] { task_value({1.0}, {std::numeric_limits<double>::infinity()}); });
}

// {
//   責務: [test_gpi_selection: 複数方策の最大が選ばれ、重みによって選択が変わることを確認する],
//   処理: [1: 2方策2行動の表で、重みごとに期待の行動・方策を確かめる] [2: 単一方策でも動くことを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [不一致なら runtime_error]
// }
void test_gpi_selection() {
    // 方策0: 行動0は (1,0)、行動1は (0,0.5)。方策1: 行動0は (0,0.2)、行動1は (2,0)。
    const std::vector<std::vector<FeatureVector>> table = {
        {{1.0, 0.0}, {0.0, 0.5}},
        {{0.0, 0.2}, {2.0, 0.0}},
    };

    // 重み (1,0) では方策1の行動1（価値2）が最大になる。
    const GpiChoice wide = select_gpi_action(table, {1.0, 0.0});
    require(wide.action_index == 1 && wide.policy_index == 1, "重み (1,0) は行動1・方策1のはず");
    require(near(wide.value, 2.0), "重み (1,0) の価値は 2 のはず");

    // 重み (0,1) では方策0の行動1（価値0.5）が最大になる。
    const GpiChoice tall = select_gpi_action(table, {0.0, 1.0});
    require(tall.action_index == 1 && tall.policy_index == 0, "重み (0,1) は行動1・方策0のはず");
    require(near(tall.value, 0.5), "重み (0,1) の価値は 0.5 のはず");

    // 全要素が 0 の重みでは全組が同点になり、行動0・方策0が選ばれる（決定的な順）。
    const GpiChoice zero = select_gpi_action(table, {0.0, 0.0});
    require(zero.action_index == 0 && zero.policy_index == 0, "全同点は行動0・方策0のはず");
    require(near(zero.value, 0.0), "全同点の価値は 0 のはず");

    // 同点で行動番号が異なる時は、行動番号が小さい方を選ぶ。
    const std::vector<std::vector<FeatureVector>> action_tie = {
        {{1.0, 0.0}, {1.0, 0.0}},
    };
    const GpiChoice action_first = select_gpi_action(action_tie, {1.0, 0.0});
    require(action_first.action_index == 0 && action_first.policy_index == 0, "行動の同点は小さい行動番号のはず");

    // 同じ行動で方策が同点なら、方策番号が小さい方を選ぶ。
    const std::vector<std::vector<FeatureVector>> policy_tie = {
        {{0.0, 0.0}},
        {{1.0, 0.0}},
        {{1.0, 0.0}},
    };
    const GpiChoice policy_first = select_gpi_action(policy_tie, {1.0, 0.0});
    require(policy_first.action_index == 0 && policy_first.policy_index == 1, "方策の同点は小さい方策番号のはず");

    // 単一方策では、その方策の内積の最大が選ばれる。
    const std::vector<std::vector<FeatureVector>> single = {{{1.0, 0.0}, {3.0, 0.0}, {2.0, 0.0}}};
    const GpiChoice only = select_gpi_action(single, {1.0, 0.0});
    require(only.action_index == 1 && only.policy_index == 0 && near(only.value, 3.0), "単一方策は行動1・価値3のはず");
}

// {
//   責務: [test_gpi_inputs: GPI の不正な入力（空、行動数の不揃い、次元不一致、非有限値）を拒否することを確認する],
//   処理: [1: 各不正入力で invalid_argument が出ることを確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [拒否されなければ runtime_error]
// }
void test_gpi_inputs() {
    expect_invalid("方策が空", [] { select_gpi_action({}, {1.0}); });
    expect_invalid("行動が空", [] { select_gpi_action({{}}, {1.0}); });
    expect_invalid("行動数が揃わない", [] { select_gpi_action({{{1.0}, {2.0}}, {{1.0}}}, {1.0}); });
    expect_invalid("次元不一致", [] { select_gpi_action({{{1.0, 2.0}}}, {1.0}); });
    expect_invalid("空の後継特徴量", [] { select_gpi_action({{{}}}, {1.0}); });
    expect_invalid("空の課題重み", [] { select_gpi_action({{{1.0}}}, {}); });
    expect_invalid("非有限の後継特徴量",
                   [] { select_gpi_action({{{std::numeric_limits<double>::infinity()}}}, {1.0}); });
}

// {
//   責務: [test_updates: ψ の TD 更新と w の推定が手計算の値になり、不正な入力を拒否することを確認する],
//   処理: [1: 非終端と終端の更新を確かめる] [2: 報酬からの重み更新を確かめる] [3: 範囲外の入力を確かめる],
//   引数: [],
//   戻り値: [],
//   エラー: [不一致なら runtime_error]
// }
void test_updates() {
    const FeatureVector next = update_successor_feature({1.0, 0.0}, {0.0, 1.0}, FeatureVector{2.0, 2.0}, 0.5, 0.5);
    require(near(next[0], 1.0) && near(next[1], 1.0), "非終端の更新は (1,1) のはず");
    const FeatureVector terminal = update_successor_feature({1.0, 0.0}, {0.0, 1.0}, std::nullopt, 0.5, 0.5);
    require(near(terminal[0], 0.5) && near(terminal[1], 0.5), "終端の更新は (0.5,0.5) のはず");

    const FeatureVector weight = update_task_weight({0.0, 0.0}, {1.0, 0.0}, 2.0, 0.5);
    require(near(weight[0], 1.0) && near(weight[1], 0.0), "重みの更新は (1,0) のはず");

    expect_invalid("γ が範囲外", [] { update_successor_feature({1.0}, {1.0}, std::nullopt, 1.5, 0.5); });
    expect_invalid("α が 0", [] { update_successor_feature({1.0}, {1.0}, std::nullopt, 0.5, 0.0); });
    expect_invalid("次の次元不一致", [] { update_successor_feature({1.0}, {1.0}, FeatureVector{1.0, 2.0}, 0.5, 0.5); });
    expect_invalid("非有限の報酬",
                   [] { update_task_weight({1.0}, {1.0}, std::numeric_limits<double>::quiet_NaN(), 0.5); });
    expect_invalid("内積の桁あふれ", [] { task_value({1e308}, {1e308}); });
}

// {
//   責務: [test_policies_and_transfer: 重み違いの方策の多様性と、抽象部分への転移の指標を確認する],
//   処理: [1: 2局面で重みごとの行動と食い違い率を確かめる] [2: 転移の一致率と損失を確かめる] [3: 不正な境界を拒否する],
//   引数: [],
//   戻り値: [],
//   エラー: [不一致なら runtime_error]
// }
void test_policies_and_transfer() {
    // 特徴量は (抽象, ゲーム固有)。局面0は両部分で最良が割れ、局面1は行動0が両方で最良になる。
    const std::vector<StateFeatures> states = {
        {{{1.0, 0.0}, {0.0, 3.0}}},
        {{{2.0, 1.0}, {1.0, 0.0}}},
    };
    const auto cautious = choose_actions(states, {1.0, 0.0});
    const auto bold = choose_actions(states, {0.0, 1.0});
    require(near(action_disagreement_rate(cautious, bold), 0.5), "食い違いは半分のはず");

    const TransferReport report = evaluate_transfer(states, {1.0, 1.0}, FeatureSchema{1, 1});
    require(near(report.agreement_rate, 0.5), "一致率は 0.5 のはず");
    require(near(report.mean_regret, 1.0), "平均損失は (3-1)/2 = 1 のはず");

    const FeatureVector moved = transfer_task_weight({1.0, 2.0}, FeatureSchema{1, 1}, FeatureSchema{1, 2});
    require(moved == FeatureVector({1.0, 0.0, 0.0}), "抽象部分だけが移るはず");

    expect_invalid("抽象部分の数が違う",
                   [] { transfer_task_weight({1.0, 2.0}, FeatureSchema{1, 1}, FeatureSchema{2, 0}); });
    expect_invalid("境界と次元の不一致", [] { transfer_task_weight({1.0}, FeatureSchema{1, 1}, FeatureSchema{1, 1}); });
    expect_invalid("局面が空", [] { choose_actions({}, {1.0}); });
    expect_invalid("行動列の長さ違い", [] { action_disagreement_rate({0}, {0, 1}); });
}

} // namespace

int main() {
    try {
        test_task_value();
        test_gpi_selection();
        test_gpi_inputs();
        test_updates();
        test_policies_and_transfer();
    } catch (const std::exception& error) {
        std::cerr << "pure_successor_features_test 失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_successor_features_test 成功\n";
    return 0;
}
