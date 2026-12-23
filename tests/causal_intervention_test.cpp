#include "kadoka/causal_intervention/causal_intervention.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::causal_intervention::apply_intervention;
using kadoka::causal_intervention::CausalEffect;
using kadoka::causal_intervention::EvaluationFn;
using kadoka::causal_intervention::Feature;
using kadoka::causal_intervention::FeatureVector;
using kadoka::causal_intervention::Intervention;
using kadoka::causal_intervention::intervention_delta;
using kadoka::causal_intervention::InterventionPlan;
using kadoka::causal_intervention::measure_causal_effects;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を報告する]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの浮動小数が許容誤差内で等しいかを判定する]",
  "処理": "[1: 差の絶対値を許容誤差と比べる]",
  "引数": "[lhs: 比較値] [rhs: 比較値]",
  "戻り値": "[same: 許容誤差内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

/* {
  "責務": "[linear_evaluator: 特徴の重み付き和を評価値とする線形の評価関数を作る]",
  "処理": "[1: 名前ごとの重みを表に保持する] [2: 特徴の値と重みの積の和を返す]",
  "引数": "[weights: 特徴名から重みへの表]",
  "戻り値": "[evaluate: 線形の評価関数]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
EvaluationFn linear_evaluator(const std::map<std::string, double>& weights) {
    return [weights](const FeatureVector& features) {
        double total = 0.0;
        for (const Feature& feature : features) {
            const auto found = weights.find(feature.name);
            if (found != weights.end())
                total += found->second * feature.value;
        }
        return total;
    };
}

/* {
  "責務": "[expect_throw: 関数が std::invalid_argument を送出することを確かめる]",
  "処理": "[1: 関数を呼ぶ] [2: invalid_argument なら成功として戻る] [3: それ以外は失敗として例外を送出する]",
  "引数": "[action: 呼び出す処理] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[action の副作用に従う]",
  "エラー": "[invalid_argument が送出されなければ runtime_error]"
} */
template <typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[test_apply_changes_only_target: 介入は指定の特徴だけを変え、基準と並び順を保つ]",
  "処理": "[1: 3特徴の並びに介入する] [2: 対象だけ値が変わったことを確かめる] [3: 基準が変わっていないことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なれば runtime_error]"
} */
void test_apply_changes_only_target() {
    const FeatureVector base{{"material", 1.0}, {"mobility", 2.0}, {"safety", 3.0}};
    const FeatureVector intervened = apply_intervention(base, Intervention{"mobility", 7.5});

    require(intervened.size() == 3, "介入後の特徴数が変わった");
    require(intervened[0].name == "material" && near(intervened[0].value, 1.0), "対象外の特徴が変わった");
    require(intervened[1].name == "mobility" && near(intervened[1].value, 7.5), "対象の値が置き換わらない");
    require(intervened[2].name == "safety" && near(intervened[2].value, 3.0), "並び順または対象外の値が変わった");
    require(near(base[1].value, 2.0), "基準の並びが変更された");
}

/* {
  "責務": "[test_apply_rejects_invalid_input: 不正な名前・重複・非有限値・存在しない特徴を拒否する]",
  "処理": "[1: 各不正入力で invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なれば runtime_error]"
} */
void test_apply_rejects_invalid_input() {
    const FeatureVector base{{"a", 1.0}, {"b", 2.0}};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    expect_throw([&] { static_cast<void>(apply_intervention(base, Intervention{"missing", 1.0})); },
                 "存在しない特徴を拒否しない");
    expect_throw([&] { static_cast<void>(apply_intervention(base, Intervention{"", 1.0})); }, "空の特徴名を拒否しない");
    expect_throw([&] { static_cast<void>(apply_intervention(base, Intervention{"a", nan})); },
                 "NaN の介入値を拒否しない");
    expect_throw([&] { static_cast<void>(apply_intervention(base, Intervention{"a", inf})); },
                 "無限大の介入値を拒否しない");

    const FeatureVector duplicated{{"a", 1.0}, {"a", 2.0}};
    expect_throw([&] { static_cast<void>(apply_intervention(duplicated, Intervention{"a", 1.0})); },
                 "重複した特徴名を拒否しない");
    const FeatureVector non_finite{{"a", inf}};
    expect_throw([&] { static_cast<void>(apply_intervention(non_finite, Intervention{"a", 1.0})); },
                 "非有限の基準値を拒否しない");
}

/* {
  "責務": "[test_delta_matches_linear_difference: 線形の評価で介入前後の差が重みと値の変化の積になる]",
  "処理": "[1: 重み2の特徴を 1 から 4 へ介入する] [2: 差が 6 になることを確かめる] [3: 重み0の特徴の差が0になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なれば runtime_error]"
} */
void test_delta_matches_linear_difference() {
    const FeatureVector base{{"a", 1.0}, {"b", 5.0}};
    const EvaluationFn evaluate = linear_evaluator({{"a", 2.0}, {"b", 0.0}});

    require(near(intervention_delta(base, Intervention{"a", 4.0}, evaluate), 6.0), "線形の差が一致しない");
    require(near(intervention_delta(base, Intervention{"b", -3.0}, evaluate), 0.0), "重み0の特徴で差が出た");
}

/* {
  "責務": "[test_measure_mean_and_max: 特徴ごとの因果効果の平均と最大（絶対値）と計画の順を確かめる]",
  "処理": "[1: 重み2の a を 0 と 3 に介入する（差は -2 と +4）] [2: 平均3・最大4を確かめる] [3: 重み0の b の効果が0であることと順序を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なれば runtime_error]"
} */
void test_measure_mean_and_max() {
    const FeatureVector base{{"a", 1.0}, {"b", 5.0}};
    const EvaluationFn evaluate = linear_evaluator({{"a", 2.0}, {"b", 0.0}});
    const std::vector<InterventionPlan> plans{{"b", {0.0, 9.0}}, {"a", {0.0, 3.0}}};

    const std::vector<CausalEffect> effects = measure_causal_effects(base, plans, evaluate);
    require(effects.size() == 2, "効果の件数が計画と一致しない");
    require(effects[0].feature == "b" && effects[1].feature == "a", "計画の順が保たれていない");
    require(effects[1].sample_count == 2, "介入回数が一致しない");
    require(near(effects[1].mean_abs_delta, 3.0), "絶対値の平均が一致しない");
    require(near(effects[1].max_abs_delta, 4.0), "絶対値の最大が一致しない");
    require(near(effects[0].mean_abs_delta, 0.0) && near(effects[0].max_abs_delta, 0.0), "重み0の効果が0でない");
}

/* {
  "責務": "[test_measure_rejects_invalid_plans: 不正な計画・評価関数を拒否する]",
  "処理": "[1: 空の評価関数・空の介入値・計画内の重複・評価値の非有限を invalid_argument で拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と異なれば runtime_error]"
} */
void test_measure_rejects_invalid_plans() {
    const FeatureVector base{{"a", 1.0}};
    const EvaluationFn evaluate = linear_evaluator({{"a", 1.0}});
    const std::vector<InterventionPlan> empty_values{{"a", {}}};
    const std::vector<InterventionPlan> duplicated{{"a", {1.0}}, {"a", {2.0}}};
    const std::vector<InterventionPlan> valid{{"a", {2.0}}};
    const EvaluationFn empty_function;
    const EvaluationFn non_finite = [](const FeatureVector&) { return std::numeric_limits<double>::quiet_NaN(); };

    expect_throw([&] { static_cast<void>(measure_causal_effects(base, valid, empty_function)); },
                 "空の評価関数を拒否しない");
    expect_throw([&] { static_cast<void>(measure_causal_effects(base, empty_values, evaluate)); },
                 "空の介入値を拒否しない");
    expect_throw([&] { static_cast<void>(measure_causal_effects(base, duplicated, evaluate)); },
                 "計画の重複を拒否しない");
    expect_throw([&] { static_cast<void>(measure_causal_effects(base, valid, non_finite)); },
                 "非有限の評価値を拒否しない");
    expect_throw(
        [&] {
            static_cast<void>(measure_causal_effects(base, std::vector<InterventionPlan>{{"zz", {1.0}}}, evaluate));
        },
        "存在しない特徴を拒否しない");
}

} // namespace

int main() {
    try {
        test_apply_changes_only_target();
        test_apply_rejects_invalid_input();
        test_delta_matches_linear_difference();
        test_measure_mean_and_max();
        test_measure_rejects_invalid_plans();
    } catch (const std::exception& error) {
        std::cerr << "causal_intervention_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "causal_intervention_test passed\n";
    return 0;
}
