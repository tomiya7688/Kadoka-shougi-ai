#include "kadoka/causal_intervention/causal_intervention.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::causal_intervention {

namespace {

/* {
  "責務": "[require_name: 特徴名が空でないことを検査する]",
  "処理": "[1: 空なら例外を送出する]",
  "引数": "[name: 検査する特徴名]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[空の名前は std::invalid_argument]"
} */
void require_name(const std::string& name) {
    if (name.empty())
        throw std::invalid_argument("特徴名は空にできません");
}

/* {
  "責務": "[require_finite: 値が有限であることを検査する]",
  "処理": "[1: NaN または無限大なら例外を送出する]",
  "引数": "[value: 検査する値] [what: 例外に出す値の説明]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[非有限値は std::invalid_argument]"
} */
void require_finite(const double value, const std::string& what) {
    if (!std::isfinite(value))
        throw std::invalid_argument(what + "は有限値である必要があります");
}

/* {
  "責務": "[validate_features: 基準の特徴の並びが名前一意・値有限であることを検査する]",
  "処理": "[1: 各特徴の名前を空でないか検査する] [2: 名前の重複を検査する] [3: 値が有限か検査する]",
  "引数": "[features: 検査する特徴の並び]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[名前の空・重複、値の非有限は std::invalid_argument]"
} */
void validate_features(const FeatureVector& features) {
    std::set<std::string> names;
    for (const Feature& feature : features) {
        require_name(feature.name);
        if (!names.insert(feature.name).second)
            throw std::invalid_argument("特徴名が重複しています: " + feature.name);
        require_finite(feature.value, "特徴の値 " + feature.name);
    }
}

/* {
  "責務": "[evaluate_checked: 評価関数を呼び、評価値が有限であることを確かめる]",
  "処理": "[1: 評価関数が空でないか確かめる] [2: 評価関数を呼ぶ] [3: 戻り値が非有限なら例外を送出する]",
  "引数": "[features: 評価する特徴の並び] [evaluate: 評価関数]",
  "戻り値": "[score: 有限の評価値]",
  "副作用": "[評価関数の副作用に従う]",
  "エラー": "[評価関数が空、または評価値が非有限は std::invalid_argument]"
} */
double evaluate_checked(const FeatureVector& features, const EvaluationFn& evaluate) {
    if (!evaluate)
        throw std::invalid_argument("評価関数が空です");
    const double score = evaluate(features);
    require_finite(score, "評価値");
    return score;
}

} // namespace

FeatureVector apply_intervention(const FeatureVector& base, const Intervention& intervention) {
    // 基準の並びを検査してから、介入先を1つだけ置き換える
    validate_features(base);
    require_name(intervention.feature);
    require_finite(intervention.value, "介入値");

    FeatureVector intervened = base;
    const auto target = std::find_if(intervened.begin(), intervened.end(),
                                     [&](const Feature& feature) { return feature.name == intervention.feature; });
    if (target == intervened.end())
        throw std::invalid_argument("介入先の特徴が存在しません: " + intervention.feature);
    target->value = intervention.value;
    return intervened;
}

double intervention_delta(const FeatureVector& base, const Intervention& intervention, const EvaluationFn& evaluate) {
    // 基準と介入後の評価の差を返す。差が非有限なら誤りとして扱う
    const double before = evaluate_checked(base, evaluate);
    const double after = evaluate_checked(apply_intervention(base, intervention), evaluate);
    const double delta = after - before;
    require_finite(delta, "評価の差");
    return delta;
}

std::vector<CausalEffect> measure_causal_effects(const FeatureVector& base, std::span<const InterventionPlan> plans,
                                                 const EvaluationFn& evaluate) {
    // 計画を検査し、基準の評価を1回だけ求めてから各介入の差を集計する
    validate_features(base);
    if (!evaluate)
        throw std::invalid_argument("評価関数が空です");

    std::set<std::string> planned;
    for (const InterventionPlan& plan : plans) {
        require_name(plan.feature);
        if (!planned.insert(plan.feature).second)
            throw std::invalid_argument("計画の特徴名が重複しています: " + plan.feature);
        if (plan.values.empty())
            throw std::invalid_argument("介入値の一覧が空です: " + plan.feature);
    }

    const double before = evaluate_checked(base, evaluate);

    std::vector<CausalEffect> effects;
    effects.reserve(plans.size());
    for (const InterventionPlan& plan : plans) {
        CausalEffect effect;
        effect.feature = plan.feature;
        effect.sample_count = plan.values.size();
        double sum_abs = 0.0;
        for (const double value : plan.values) {
            const FeatureVector intervened = apply_intervention(base, Intervention{plan.feature, value});
            const double delta = evaluate_checked(intervened, evaluate) - before;
            require_finite(delta, "評価の差");
            const double magnitude = std::abs(delta);
            sum_abs += magnitude;
            effect.max_abs_delta = std::max(effect.max_abs_delta, magnitude);
        }
        effect.mean_abs_delta = sum_abs / static_cast<double>(effect.sample_count);
        effects.push_back(std::move(effect));
    }
    return effects;
}

} // namespace kadoka::causal_intervention
