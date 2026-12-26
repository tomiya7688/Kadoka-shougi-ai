#include "kadoka/fuzzy/fuzzy_logic.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace kadoka::fuzzy {

namespace {

// {
//   責務: [is_finite_value: 値が有限かを調べる],
//   引数: [x: 調べる値],
//   戻り値: [NaNと無限大でなければtrue],
//   処理: [1: std::isfinite の結果を返す],
//   副作用: [なし]
// }
bool is_finite_value(double x) {
    return std::isfinite(x);
}

// {
//   責務: [valid_samples_config: 重心計算の設定が有効かを調べる],
//   引数: [config: 検査する設定],
//   戻り値: [有効ならtrue],
//   処理: [1: 定義域の端点が有限で下端が上端より小さいかを調べる] [2: 標本点が2以上かを調べる] [3: 基準値が有限かを調べる],
//   副作用: [なし]
// }
bool valid_samples_config(const MamdaniConfig& config) {
    return is_finite_value(config.universe_min) && is_finite_value(config.universe_max) &&
           config.universe_min < config.universe_max && config.samples >= 2 && is_finite_value(config.fallback_value);
}

// {
//   責務: [valid_values: 入力値の個数が入力変数と一致し、有限値だけで構成されるかを調べる],
//   引数: [inputs: 入力変数の一覧] [values: 入力値],
//   戻り値: [値の個数が入力変数と一致すればtrue],
//   処理: [1: 個数を比べる],
//   副作用: [なし],
//   補足: ["欠損（nullopt）と非有限の値は欠損として扱うため、ここでは拒否しない"]
// }
bool valid_values(const std::vector<Variable>& inputs, const std::vector<std::optional<double>>& values) {
    return inputs.size() == values.size();
}

// {
//   責務: [invalid_fallback: 理由付きの基準値の結果を作る],
//   引数: [reason: fallback理由] [fallback_value: 基準値] [trace: 評価済みのtrace（無ければ空）],
//   戻り値: [InferenceResult],
//   処理: [1: 値と理由を設定する] [2: traceを移す],
//   副作用: [なし]
// }
InferenceResult make_fallback(FallbackReason reason, double fallback_value, std::vector<RuleTrace> trace) {
    InferenceResult result;
    result.value = fallback_value;
    result.reason = reason;
    result.trace = std::move(trace);
    return result;
}

} // namespace

// {
//   責務: [triangle: 三角membershipを作る],
//   引数: [a: 立ち上がり始める点] [b: 頂点] [c: 戻り切る点],
//   戻り値: [作成できた場合はMembership、不正なら std::nullopt],
//   処理: [1: 有限性と順序を検査する] [2: 台形(a,b,b,c)として作る],
//   副作用: [なし]
// }
std::optional<Membership> Membership::triangle(double a, double b, double c) {
    return trapezoid(a, b, b, c);
}

// {
//   責務: [trapezoid: 台形membershipを作る],
//   引数: [a: 立ち上がり始める点] [b: 所属度1の左端] [c: 所属度1の右端] [d: 所属度0に戻る点],
//   戻り値: [作成できた場合はMembership、不正なら std::nullopt],
//   処理: [1: 全値が有限かを調べる] [2: a<=b<=c<=d かつ a<d を調べる] [3: 各値を設定する],
//   副作用: [なし]
// }
std::optional<Membership> Membership::trapezoid(double a, double b, double c, double d) {
    if (!is_finite_value(a) || !is_finite_value(b) || !is_finite_value(c) || !is_finite_value(d)) {
        return std::nullopt;
    }
    if (!(a <= b && b <= c && c <= d && a < d)) {
        return std::nullopt;
    }
    Membership membership;
    membership.a = a;
    membership.b = b;
    membership.c = c;
    membership.d = d;
    return membership;
}

// {
//   責務: [degree: 入力値の所属度を0以上1以下で返す],
//   引数: [x: 所属度を求める値],
//   戻り値: [所属度。xが有限でなければ std::nullopt],
//   処理: [1: 非有限なら欠損として返す] [2: 範囲外は0] [3: 頂点区間は1] [4: 左右の斜辺は直線補間する],
//   副作用: [なし]
// }
std::optional<double> Membership::degree(double x) const {
    if (!is_finite_value(x)) {
        return std::nullopt;
    }
    if (x < a || x > d) {
        return 0.0;
    }
    if (x >= b && x <= c) {
        return 1.0;
    }
    if (x < b) {
        // a <= x < b の時 b > a なので割り算は安全。
        return (x - a) / (b - a);
    }
    // c < x <= d の時 d > c なので割り算は安全。
    return (d - x) / (d - c);
}

// {
//   責務: [fuzzy_and: 2つの所属度の論理積をminで返す],
//   引数: [lhs: 一方の所属度] [rhs: もう一方の所属度],
//   戻り値: [小さい方の値],
//   処理: [1: std::min を返す],
//   副作用: [なし]
// }
double fuzzy_and(double lhs, double rhs) {
    return std::min(lhs, rhs);
}

// {
//   責務: [fuzzy_or: 2つの所属度の論理和をmaxで返す],
//   引数: [lhs: 一方の所属度] [rhs: もう一方の所属度],
//   戻り値: [大きい方の値],
//   処理: [1: std::max を返す],
//   副作用: [なし]
// }
double fuzzy_or(double lhs, double rhs) {
    return std::max(lhs, rhs);
}

// {
//   責務: [fuzzy_not: 所属度の否定を1 - x で返す],
//   引数: [x: 所属度],
//   戻り値: [1 - x],
//   処理: [1: 1 から x を引く],
//   副作用: [なし]
// }
double fuzzy_not(double x) {
    return 1.0 - x;
}

// {
//   責務: [validate_rules: 規則集合が推論に使える形かを検査する],
//   引数: [rules: 検査する規則集合] [inputs: 入力変数の一覧] [output_set_count: 後件の概念数] [mamdani: Mamdani型として検査するか],
//   戻り値: [問題が無ければtrue、不正があればfalse],
//   処理: [1: IDの空と重複を調べる] [2: 前件の個数と番号を調べる] [3: 重みの範囲を調べる] [4: Mamdani型なら後件の番号を調べる],
//   副作用: [なし]
// }
bool validate_rules(const std::vector<Rule>& rules, const std::vector<Variable>& inputs, std::size_t output_set_count,
                    bool mamdani) {
    std::set<std::string> ids;
    for (const Rule& rule : rules) {
        if (rule.id.empty() || !ids.insert(rule.id).second) {
            return false;
        }
        if (rule.antecedents.empty()) {
            return false;
        }
        if (!is_finite_value(rule.weight) || rule.weight < 0.0 || rule.weight > 1.0) {
            return false;
        }
        for (const RuleAntecedent& antecedent : rule.antecedents) {
            if (antecedent.input_index >= inputs.size()) {
                return false;
            }
            if (antecedent.set_index >= inputs[antecedent.input_index].sets.size()) {
                return false;
            }
        }
        if (mamdani && rule.output_set >= output_set_count) {
            return false;
        }
    }
    return true;
}

// {
//   責務: [evaluate_rules: 入力に対して全規則の前件を評価し、規則ごとの発火結果を返す],
//   引数: [rules: 評価する規則集合] [inputs: 入力変数の一覧] [values: 入力値。欠損はnullopt],
//   戻り値: [規則と同じ順の RuleTrace の一覧],
//   処理: [1: 前件の所属度の min を取る] [2: 欠損が1つでもあれば MissingInput にする] [3: 重みを掛けて0より大きければ Fired にする],
//   副作用: [なし]
// }
std::vector<RuleTrace> evaluate_rules(const std::vector<Rule>& rules, const std::vector<Variable>& inputs,
                                      const std::vector<std::optional<double>>& values) {
    std::vector<RuleTrace> traces;
    traces.reserve(rules.size());
    for (const Rule& rule : rules) {
        RuleTrace trace;
        trace.id = rule.id;
        double firing = 1.0;
        bool missing = false;
        for (const RuleAntecedent& antecedent : rule.antecedents) {
            const std::optional<double>& value = values[antecedent.input_index];
            if (!value) {
                missing = true;
                break;
            }
            const std::optional<double> degree =
                inputs[antecedent.input_index].sets[antecedent.set_index].membership.degree(*value);
            if (!degree) {
                missing = true;
                break;
            }
            firing = fuzzy_and(firing, *degree);
        }
        if (missing) {
            trace.status = RuleStatus::MissingInput;
            trace.degree = 0.0;
        } else {
            const double weighted = rule.weight * firing;
            if (weighted > 0.0) {
                trace.status = RuleStatus::Fired;
                trace.degree = weighted;
            } else {
                trace.status = RuleStatus::NotFired;
                trace.degree = 0.0;
            }
        }
        traces.push_back(trace);
    }
    return traces;
}

// {
//   責務: [infer_mamdani: Mamdani型推論（AND=min、含意=min、集約=max、重心法）で出力の値を求める],
//   引数: [inputs: 入力変数の一覧] [values: 入力値。欠損はnullopt] [output: 出力変数の概念集合] [rules: 規則集合] [config: 重心計算の設定],
//   戻り値: [推論結果。不正・発火なし・分母0は config.fallback_value を返す],
//   処理: [1: 設定・入力・規則を検査する] [2: 規則を評価する] [3: 標本点ごとに min 含意と max 集約を計算する] [4: 面積が正なら重心を返す],
//   副作用: [なし]
// }
InferenceResult infer_mamdani(const std::vector<Variable>& inputs, const std::vector<std::optional<double>>& values,
                              const Variable& output, const std::vector<Rule>& rules, const MamdaniConfig& config) {
    if (!valid_samples_config(config) || !valid_values(inputs, values)) {
        return make_fallback(FallbackReason::InvalidInput, config.fallback_value, {});
    }
    if (!validate_rules(rules, inputs, output.sets.size(), true)) {
        return make_fallback(FallbackReason::InvalidRule, config.fallback_value, {});
    }

    std::vector<RuleTrace> trace = evaluate_rules(rules, inputs, values);

    // 発火した規則の後件と発火度だけを使い、標本点ごとに集約する。
    std::vector<std::pair<std::size_t, double>> fired;
    for (std::size_t i = 0; i < rules.size(); ++i) {
        if (trace[i].status == RuleStatus::Fired) {
            fired.emplace_back(rules[i].output_set, trace[i].degree);
        }
    }
    if (fired.empty()) {
        return make_fallback(FallbackReason::NoRuleFired, config.fallback_value, std::move(trace));
    }

    const double step = (config.universe_max - config.universe_min) / static_cast<double>(config.samples - 1);
    double area = 0.0;
    double moment = 0.0;
    for (std::size_t i = 0; i < config.samples; ++i) {
        const double x = config.universe_min + step * static_cast<double>(i);
        double aggregated = 0.0;
        for (const auto& [set_index, degree] : fired) {
            const double membership = output.sets[set_index].membership.degree(x).value_or(0.0);
            // Mamdani の含意は min（発火度で後件を切り取る）。
            aggregated = std::max(aggregated, std::min(degree, membership));
        }
        area += aggregated;
        moment += x * aggregated;
    }
    if (!(area > 0.0)) {
        return make_fallback(FallbackReason::ZeroArea, config.fallback_value, std::move(trace));
    }

    InferenceResult result;
    result.value = moment / area;
    result.reason = FallbackReason::None;
    result.trace = std::move(trace);
    return result;
}

// {
//   責務: [infer_sugeno: Sugeno型推論（発火度による重み付き平均）で出力の値を求める],
//   引数: [inputs: 入力変数の一覧] [values: 入力値。欠損はnullopt] [rules: 規則集合] [fallback_value: 基準値],
//   戻り値: [推論結果。不正・発火なし・総和0は fallback_value を返す],
//   処理: [1: 入力・規則を検査する] [2: 規則を評価する] [3: 発火度と定数値の積の総和を、発火度の総和で割る],
//   副作用: [なし]
// }
InferenceResult infer_sugeno(const std::vector<Variable>& inputs, const std::vector<std::optional<double>>& values,
                             const std::vector<Rule>& rules, double fallback_value) {
    if (!is_finite_value(fallback_value) || !valid_values(inputs, values)) {
        return make_fallback(FallbackReason::InvalidInput, fallback_value, {});
    }
    if (!validate_rules(rules, inputs, 0, false)) {
        return make_fallback(FallbackReason::InvalidRule, fallback_value, {});
    }

    std::vector<RuleTrace> trace = evaluate_rules(rules, inputs, values);
    double weight_sum = 0.0;
    double weighted_sum = 0.0;
    bool any_fired = false;
    for (std::size_t i = 0; i < rules.size(); ++i) {
        if (trace[i].status != RuleStatus::Fired) {
            continue;
        }
        any_fired = true;
        weight_sum += trace[i].degree;
        weighted_sum += trace[i].degree * rules[i].constant_output;
    }
    if (!any_fired) {
        return make_fallback(FallbackReason::NoRuleFired, fallback_value, std::move(trace));
    }
    if (!(weight_sum > 0.0)) {
        return make_fallback(FallbackReason::ZeroArea, fallback_value, std::move(trace));
    }

    InferenceResult result;
    result.value = weighted_sum / weight_sum;
    result.reason = FallbackReason::None;
    result.trace = std::move(trace);
    return result;
}

// {
//   責務: [validate_feature_spec: 特徴量定義が推論に使える形かを検査する],
//   引数: [spec: 検査する特徴量定義],
//   戻り値: [名前が空でなく、範囲と範囲の差が有限で下端が上端より小さく、版が1以上ならtrue],
//   処理: [1: 名前が空でないかを調べる] [2: 範囲と範囲の差の有限性と順序を調べる] [3: 版が1以上かを調べる],
//   副作用: [なし]
// }
bool validate_feature_spec(const FeatureSpec& spec) {
    return !spec.name.empty() && is_finite_value(spec.min_value) && is_finite_value(spec.max_value) &&
           is_finite_value(spec.max_value - spec.min_value) && spec.min_value < spec.max_value && spec.version >= 1;
}

// {
//   責務: [normalize_feature: 観測値を特徴量定義に従って正規化する。欠損と0を区別したまま返す],
//   引数: [spec: 特徴量定義] [raw: 観測値。欠損はnullopt],
//   戻り値: [正規化後の値。raw が欠損・非有限、または定義が不正なら nullopt],
//   処理: [1: 定義を検査し不正なら nullopt を返す] [2: raw が欠損・非有限なら nullopt を返す] [3: None なら raw をそのまま返す] [4: Linear01 は範囲に切り詰めてから (x - min) / (max - min) を返す],
//   副作用: [なし]
// }
std::optional<double> normalize_feature(const FeatureSpec& spec, std::optional<double> raw) {
    if (!raw.has_value() || !is_finite_value(*raw) || !validate_feature_spec(spec)) {
        return std::nullopt;
    }
    if (spec.normalization == FeatureNormalization::None) {
        return raw;
    }
    const double clamped = std::clamp(*raw, spec.min_value, spec.max_value);
    return (clamped - spec.min_value) / (spec.max_value - spec.min_value);
}

} // namespace kadoka::fuzzy
