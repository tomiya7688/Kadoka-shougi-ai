#include "kadoka/fuzzy/fuzzy_logic.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fz = kadoka::fuzzy;

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを調べる],
//   引数: [lhs: 一方の値] [rhs: もう一方の値] [eps: 許容誤差],
//   戻り値: [差が eps 以下ならtrue],
//   処理: [1: 絶対差を求めて比べる]
// }
bool near(double lhs, double rhs, double eps = 1e-9) {
    return std::fabs(lhs - rhs) <= eps;
}

// {
//   責務: [make_membership: 不正でないと分かっている台形を作る],
//   引数: [a: 立ち上がり始め] [b: 左端] [c: 右端] [d: 0に戻る点],
//   戻り値: [作成したMembership],
//   処理: [1: trapezoid を呼ぶ] [2: 空なら例外を送出する]
// }
fz::Membership make_membership(double a, double b, double c, double d) {
    const auto membership = fz::Membership::trapezoid(a, b, c, d);
    expect(membership.has_value(), "valid trapezoid was rejected");
    return *membership;
}

// {
//   責務: [test_membership_boundaries: 三角・台形の端点、頂点、範囲外、欠損の境界を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 三角の端点0と頂点1を確かめる] [2: 台形の平坦部と斜辺を確かめる] [3: 非有限入力を欠損として返すことを確かめる]
// }
void test_membership_boundaries() {
    const auto triangle = fz::Membership::triangle(0.0, 5.0, 10.0);
    expect(triangle.has_value(), "triangle(0,5,10) was rejected");
    expect(near(*triangle->degree(0.0), 0.0), "triangle left endpoint must be 0");
    expect(near(*triangle->degree(5.0), 1.0), "triangle peak must be 1");
    expect(near(*triangle->degree(10.0), 0.0), "triangle right endpoint must be 0");
    expect(near(*triangle->degree(2.5), 0.5), "triangle slope must be linear");
    expect(near(*triangle->degree(-1.0), 0.0), "x below range must be 0");
    expect(near(*triangle->degree(11.0), 0.0), "x above range must be 0");

    // 三角の頂点を左端で作ると、a == b の肩になり a で所属度1になる。
    const auto shoulder = make_membership(0.0, 0.0, 4.0, 8.0);
    expect(near(*shoulder.degree(0.0), 1.0), "shoulder at a == b must be 1");
    expect(near(*shoulder.degree(4.0), 1.0), "plateau right end must be 1");
    expect(near(*shoulder.degree(6.0), 0.5), "right slope must be linear");

    const auto trapezoid = make_membership(0.0, 2.0, 6.0, 8.0);
    expect(near(*trapezoid.degree(1.0), 0.5), "left slope must be linear");
    expect(near(*trapezoid.degree(4.0), 1.0), "plateau must be 1");
    expect(near(*trapezoid.degree(7.0), 0.5), "right slope must be linear");

    expect(!trapezoid.degree(std::numeric_limits<double>::quiet_NaN()).has_value(), "NaN must be missing, not 0");
    expect(!trapezoid.degree(std::numeric_limits<double>::infinity()).has_value(), "infinity must be missing, not 0");
}

// {
//   責務: [test_membership_rejects_invalid: 不正な台形・三角パラメータが拒否されることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 順序違反を拒否する] [2: a == d の退化を拒否する] [3: 非有限値を拒否する]
// }
void test_membership_rejects_invalid() {
    expect(!fz::Membership::triangle(1.0, 0.0, 2.0).has_value(), "reversed triangle must be rejected");
    expect(!fz::Membership::trapezoid(0.0, 3.0, 2.0, 4.0).has_value(), "b > c must be rejected");
    expect(!fz::Membership::trapezoid(2.0, 2.0, 2.0, 2.0).has_value(), "degenerate a == d must be rejected");
    expect(!fz::Membership::triangle(0.0, 0.0, 0.0).has_value(), "zero-width triangle must be rejected");
    expect(!fz::Membership::trapezoid(0.0, std::numeric_limits<double>::quiet_NaN(), 1.0, 2.0).has_value(),
           "NaN parameter must be rejected");
    expect(!fz::Membership::triangle(0.0, 1.0, std::numeric_limits<double>::infinity()).has_value(),
           "infinite parameter must be rejected");
}

// {
//   責務: [test_operators: min/max/NOT の演算と、重なった所属の扱いを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: AND=min を確かめる] [2: OR=max を確かめる] [3: NOT=1-x を確かめる] [4: 0.5と0.5の重なりを両方残すことを確かめる]
// }
void test_operators() {
    expect(near(fz::fuzzy_and(0.3, 0.7), 0.3), "AND must be min");
    expect(near(fz::fuzzy_or(0.3, 0.7), 0.7), "OR must be max");
    expect(near(fz::fuzzy_not(0.25), 0.75), "NOT must be 1 - x");
    expect(near(fz::fuzzy_and(0.0, 1.0), 0.0), "AND with 0 must be 0");

    // 所属度は確率ではないため、同じ入力が2つの概念に同時に0.5で重なれる。
    const fz::Variable input{
        "risk", {{"low", make_membership(0.0, 0.0, 2.0, 4.0)}, {"mid", make_membership(2.0, 4.0, 4.0, 6.0)}}};
    const std::vector<fz::Variable> inputs{input};
    const std::vector<std::optional<double>> values{3.0};
    expect(near(*input.sets[0].membership.degree(3.0), 0.5), "low must overlap at 0.5");
    expect(near(*input.sets[1].membership.degree(3.0), 0.5), "mid must overlap at 0.5");
    const std::vector<fz::Rule> rules{
        fz::Rule{"r_low", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0},
        fz::Rule{"r_mid", {fz::RuleAntecedent{0, 1}}, 0, 0.0, 1.0},
    };
    const auto traces = fz::evaluate_rules(rules, inputs, values);
    expect(traces[0].status == fz::RuleStatus::Fired && traces[1].status == fz::RuleStatus::Fired,
           "overlapping sets must both fire");
}

// {
//   責務: [test_missing_and_zero: 欠損入力と所属度0の規則が区別されることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 欠損入力の規則を MissingInput にする] [2: 所属度0の規則を NotFired にする] [3: 重み0を NotFired にする] [4: 非有限入力を欠損にする]
// }
void test_missing_and_zero() {
    const fz::Variable input{"king_danger", {{"safe", make_membership(0.0, 0.0, 2.0, 4.0)}}};
    const std::vector<fz::Variable> inputs{input};
    const std::vector<fz::Rule> rules{
        fz::Rule{"r_missing", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0},
        fz::Rule{"r_zero", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0},
        fz::Rule{"r_weight_zero", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 0.0},
    };

    const auto missing = fz::evaluate_rules(rules, inputs, {std::nullopt});
    expect(missing[0].status == fz::RuleStatus::MissingInput, "absent input must be MissingInput");
    expect(missing[0].degree == 0.0, "missing degree must be 0 in trace");

    const auto zero = fz::evaluate_rules(rules, inputs, {std::optional<double>(9.0)});
    expect(zero[1].status == fz::RuleStatus::NotFired, "membership 0 must be NotFired, not MissingInput");
    expect(zero[2].status == fz::RuleStatus::NotFired, "weight 0 must be NotFired");

    const auto nan_value =
        fz::evaluate_rules(rules, inputs, {std::optional<double>(std::numeric_limits<double>::quiet_NaN())});
    expect(nan_value[0].status == fz::RuleStatus::MissingInput, "NaN input must be MissingInput");
}

// {
//   責務: [test_mamdani_centroid: Mamdani型の重心が対称な場合の既知値に一致することを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 対称な出力集合の1規則で重心が中心になることを確かめる] [2: 発火度で切り取っても対称なら中心のままか確かめる] [3: 発火度0.5で後件が切り取られた時の値を確かめる]
// }
void test_mamdani_centroid() {
    const fz::Variable input{"attack", {{"high", make_membership(0.0, 10.0, 10.0, 10.0 + 1e-3)}}};
    const fz::Variable output{
        "priority",
        {{"very_high", make_membership(0.0, 5.0, 5.0, 10.0)}, {"high", make_membership(0.0, 2.0, 2.0, 4.0)}}};
    const std::vector<fz::Variable> inputs{input};
    const std::vector<fz::Rule> rules{fz::Rule{"r_top", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0}};
    const fz::MamdaniConfig config{0.0, 10.0, 101, -1.0};

    const auto full = fz::infer_mamdani(inputs, {std::optional<double>(10.0)}, output, rules, config);
    expect(full.reason == fz::FallbackReason::None, "single fired rule must not fall back");
    expect(near(full.value, 5.0, 1e-9), "symmetric output centroid must be the peak center");

    // 発火度0.5で後件を min 切り取りしても、三角が対称なら重心は中心のまま。
    const fz::Variable half_input{"attack", {{"high", make_membership(0.0, 0.0, 0.0, 2.0)}}};
    const std::vector<fz::Variable> half_inputs{half_input};
    const auto half = fz::infer_mamdani(half_inputs, {std::optional<double>(1.0)}, output, rules, config);
    expect(near(half.value, 5.0, 1e-9), "clipping a symmetric set must keep the centroid");
    expect(near(half.trace[0].degree, 0.5), "degree must be recorded in trace");
}

// {
//   責務: [test_mamdani_fallbacks: Mamdani型の発火なし・分母0・不正入力が基準値と理由で返ることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 発火なしでNoRuleFiredを返す] [2: 出力集合が定義域外で分母0ならZeroAreaを返す] [3: 欠損入力だけならNoRuleFiredになる] [4: 標本点が1つ以下ならInvalidInputを返す]
// }
void test_mamdani_fallbacks() {
    const fz::Variable input{"attack", {{"high", make_membership(0.0, 10.0, 10.0, 11.0)}}};
    const fz::Variable output{"priority", {{"very_high", make_membership(0.0, 5.0, 5.0, 10.0)}}};
    const fz::Variable far_output{"priority", {{"far", make_membership(20.0, 25.0, 25.0, 30.0)}}};
    const std::vector<fz::Variable> inputs{input};
    const std::vector<fz::Rule> rules{fz::Rule{"r_top", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0}};
    const fz::MamdaniConfig config{0.0, 10.0, 101, -7.0};

    const auto not_fired = fz::infer_mamdani(inputs, {std::optional<double>(0.0)}, output, rules, config);
    expect(not_fired.reason == fz::FallbackReason::NoRuleFired, "no fired rule must use NoRuleFired");
    expect(near(not_fired.value, -7.0), "fallback value must be returned");

    const auto missing = fz::infer_mamdani(inputs, {std::nullopt}, output, rules, config);
    expect(missing.reason == fz::FallbackReason::NoRuleFired, "missing input must not fire");
    expect(missing.trace[0].status == fz::RuleStatus::MissingInput, "missing input must be traced");

    const std::vector<fz::Rule> rules_far{fz::Rule{"r_far", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0}};
    const auto zero_area = fz::infer_mamdani(inputs, {std::optional<double>(10.0)}, far_output, rules_far, config);
    expect(zero_area.reason == fz::FallbackReason::ZeroArea, "zero denominator must be recorded as ZeroArea");
    expect(near(zero_area.value, -7.0), "zero denominator must return the explicit fallback");

    const fz::MamdaniConfig bad_config{0.0, 10.0, 1, -7.0};
    const auto bad = fz::infer_mamdani(inputs, {std::optional<double>(10.0)}, output, rules, bad_config);
    expect(bad.reason == fz::FallbackReason::InvalidInput, "samples below 2 must be InvalidInput");

    const fz::MamdaniConfig reversed_config{10.0, 0.0, 101, -7.0};
    const auto reversed = fz::infer_mamdani(inputs, {std::optional<double>(10.0)}, output, rules, reversed_config);
    expect(reversed.reason == fz::FallbackReason::InvalidInput, "reversed universe must be InvalidInput");

    const auto size_mismatch = fz::infer_mamdani(inputs, {}, output, rules, config);
    expect(size_mismatch.reason == fz::FallbackReason::InvalidInput, "input count mismatch must be InvalidInput");
}

// {
//   責務: [test_conflicting_rules: 競合する規則が恣意的に上書きされず、両方のtraceに残ることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 高い出力と低い出力の規則を同時に発火させる] [2: 両方がFiredとして残ることを確かめる] [3: 結果が両方の集約の間に入ることを確かめる]
// }
void test_conflicting_rules() {
    const fz::Variable input{"attack", {{"high", make_membership(0.0, 10.0, 10.0, 11.0)}}};
    const fz::Variable output{
        "priority",
        {{"very_high", make_membership(6.0, 8.0, 8.0, 10.0)}, {"low", make_membership(0.0, 1.0, 1.0, 3.0)}}};
    const std::vector<fz::Variable> inputs{input};
    const std::vector<fz::Rule> rules{
        fz::Rule{"r_attack", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0},
        fz::Rule{"r_defend", {fz::RuleAntecedent{0, 0}}, 1, 0.0, 1.0},
    };
    const fz::MamdaniConfig config{0.0, 10.0, 201, 0.0};
    const auto result = fz::infer_mamdani(inputs, {std::optional<double>(10.0)}, output, rules, config);
    expect(result.trace.size() == 2, "trace must hold every rule");
    expect(result.trace[0].status == fz::RuleStatus::Fired && result.trace[1].status == fz::RuleStatus::Fired,
           "both conflicting rules must fire");
    expect(result.value > 1.0 && result.value < 8.0, "aggregated value must lie between the conflicting consequents");
}

// {
//   責務: [test_sugeno: Sugeno型の重み付き平均と発火なし・不正時の基準値を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 発火度の重みつき平均を既知値と比べる] [2: 全規則が欠損なら基準値を返す] [3: 未知の入力番号の規則はInvalidRuleにする]
// }
void test_sugeno() {
    const fz::Variable input{"attack", {{"high", make_membership(0.0, 10.0, 10.0, 11.0)}}};
    const std::vector<fz::Variable> inputs{input};
    const std::vector<fz::Rule> rules{
        fz::Rule{"s_a", {fz::RuleAntecedent{0, 0}}, 0, 10.0, 1.0},
        fz::Rule{"s_b", {fz::RuleAntecedent{0, 0}}, 0, 20.0, 0.5},
    };
    const auto result = fz::infer_sugeno(inputs, {std::optional<double>(10.0)}, rules, -1.0);
    expect(result.reason == fz::FallbackReason::None, "fired Sugeno rules must not fall back");
    expect(near(result.value, 20.0 / 1.5, 1e-9), "Sugeno must be the degree-weighted mean");

    const auto missing = fz::infer_sugeno(inputs, {std::nullopt}, rules, -1.0);
    expect(missing.reason == fz::FallbackReason::NoRuleFired, "all missing must be NoRuleFired");
    expect(near(missing.value, -1.0), "Sugeno fallback value must be returned");

    const std::vector<fz::Rule> unknown{fz::Rule{"s_bad", {fz::RuleAntecedent{3, 0}}, 0, 1.0, 1.0}};
    const auto invalid = fz::infer_sugeno(inputs, {std::optional<double>(10.0)}, unknown, -1.0);
    expect(invalid.reason == fz::FallbackReason::InvalidRule, "unknown input index must be InvalidRule");
}

// {
//   責務: [test_rule_validation: 規則集合の不正（ID重複・空の前件・重み範囲外・後件番号外）が拒否されることを検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: ID重複を拒否する] [2: 前件0件を拒否する] [3: 重みの範囲外を拒否する] [4: 後件の番号外を拒否する]
// }
void test_rule_validation() {
    const fz::Variable input{"attack", {{"high", make_membership(0.0, 10.0, 10.0, 11.0)}}};
    const std::vector<fz::Variable> inputs{input};

    const std::vector<fz::Rule> duplicate{
        fz::Rule{"same", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0},
        fz::Rule{"same", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0},
    };
    expect(!fz::validate_rules(duplicate, inputs, 1, true), "duplicate ID must be rejected");

    const std::vector<fz::Rule> empty_antecedent{fz::Rule{"empty", {}, 0, 0.0, 1.0}};
    expect(!fz::validate_rules(empty_antecedent, inputs, 1, true), "rule without antecedent must be rejected");

    const std::vector<fz::Rule> over_weight{fz::Rule{"heavy", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.5}};
    expect(!fz::validate_rules(over_weight, inputs, 1, true), "weight above 1 must be rejected");

    const std::vector<fz::Rule> bad_output{fz::Rule{"out", {fz::RuleAntecedent{0, 0}}, 4, 0.0, 1.0}};
    expect(!fz::validate_rules(bad_output, inputs, 1, true), "output index out of range must be rejected");
    expect(fz::validate_rules(bad_output, inputs, 1, false), "Sugeno does not use output_set");

    const std::vector<fz::Rule> empty_id{fz::Rule{"", {fz::RuleAntecedent{0, 0}}, 0, 0.0, 1.0}};
    expect(!fz::validate_rules(empty_id, inputs, 1, true), "empty ID must be rejected");
}

} // namespace

// {
//   責務: [main: ファジィ推論の全テストを順に実行し、1つでも失敗すれば非0で終了する],
//   引数: [なし],
//   戻り値: [0なら全て成功、1なら失敗],
//   処理: [1: 各テストを実行する] [2: 例外を捕まえて失敗を表示する]
// }
// {
//   責務: [test_feature_spec: 特徴量定義の検査と正規化の境界・欠損と0の区別を検証する],
//   引数: [なし],
//   戻り値: [なし],
//   処理: [1: 不正な定義が拒否されることを確かめる] [2: 欠損と非有限が nullopt になることを確かめる] [3: 観測値0が欠損と区別されることを確かめる] [4: 範囲の端と範囲外の切り詰めを確かめる] [5: None は値を変えないことを確かめる]
// }
void test_feature_spec() {
    fz::FeatureSpec spec;
    spec.name = "玉周辺の敵の利き";
    spec.unit = "枚";
    spec.min_value = 0.0;
    spec.max_value = 10.0;
    spec.normalization = fz::FeatureNormalization::Linear01;
    expect(fz::validate_feature_spec(spec), "valid feature spec was rejected");

    fz::FeatureSpec empty_name = spec;
    empty_name.name.clear();
    expect(!fz::validate_feature_spec(empty_name), "empty name must be rejected");

    fz::FeatureSpec equal_range = spec;
    equal_range.max_value = equal_range.min_value;
    expect(!fz::validate_feature_spec(equal_range), "min == max must be rejected");

    fz::FeatureSpec infinite_range = spec;
    infinite_range.max_value = std::numeric_limits<double>::infinity();
    expect(!fz::validate_feature_spec(infinite_range), "infinite max must be rejected");

    fz::FeatureSpec overflow_range = spec;
    overflow_range.min_value = -std::numeric_limits<double>::max();
    overflow_range.max_value = std::numeric_limits<double>::max();
    expect(!fz::validate_feature_spec(overflow_range), "range whose width overflows must be rejected");

    fz::FeatureSpec zero_version = spec;
    zero_version.version = 0;
    expect(!fz::validate_feature_spec(zero_version), "version 0 must be rejected");

    expect(!fz::normalize_feature(spec, std::nullopt).has_value(), "missing input must stay missing");
    expect(!fz::normalize_feature(spec, std::numeric_limits<double>::quiet_NaN()).has_value(),
           "NaN must be treated as missing");
    expect(!fz::normalize_feature(empty_name, 5.0).has_value(), "invalid spec must yield nullopt");

    const auto zero = fz::normalize_feature(spec, 0.0);
    expect(zero.has_value() && near(*zero, 0.0), "observed 0 must be 0, distinct from missing");
    const auto lower = fz::normalize_feature(spec, -3.0);
    expect(lower.has_value() && near(*lower, 0.0), "values below min must clamp to 0");
    const auto middle = fz::normalize_feature(spec, 5.0);
    expect(middle.has_value() && near(*middle, 0.5), "midpoint must normalize to 0.5");
    const auto upper = fz::normalize_feature(spec, 10.0);
    expect(upper.has_value() && near(*upper, 1.0), "max must normalize to 1");
    const auto over = fz::normalize_feature(spec, 13.0);
    expect(over.has_value() && near(*over, 1.0), "values above max must clamp to 1");

    fz::FeatureSpec raw_spec = spec;
    raw_spec.normalization = fz::FeatureNormalization::None;
    const auto raw = fz::normalize_feature(raw_spec, 13.0);
    expect(raw.has_value() && near(*raw, 13.0), "None normalization must keep the value");
}

int main() {
    try {
        test_membership_boundaries();
        test_membership_rejects_invalid();
        test_operators();
        test_missing_and_zero();
        test_mamdani_centroid();
        test_mamdani_fallbacks();
        test_conflicting_rules();
        test_sugeno();
        test_rule_validation();
        test_feature_spec();
    } catch (const std::exception& error) {
        std::cerr << "fuzzy_logic_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fuzzy_logic_test passed\n";
    return 0;
}
