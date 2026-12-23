#include "kadoka/bonanza_ranking/ranking_loss.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace kadoka::bonanza_ranking {

namespace {

/* {
  "責務": "値が有限かを確かめ、有限でなければ例外を送出する",
  "処理": ["1: std::isfinite で判定する", "2: 有限でなければ名前付きの例外を送出する"],
  "引数": {"value": "検査する値", "name": "例外文に出す引数名"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "値が非有限なら std::invalid_argument"
} */
void require_finite(const double value, const std::string& name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(name + " must be finite");
}

/* {
  "責務": "温度 tau が有限かつ正かを確かめる",
  "処理": ["1: 有限かつ0より大きいかを判定する", "2: 違えば例外を送出する"],
  "引数": {"tau": "温度"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "tau が非有限または0以下なら std::invalid_argument"
} */
void require_tau(const double tau) {
    if (!std::isfinite(tau) || tau <= 0.0)
        throw std::invalid_argument("tau must be finite and positive");
}

/* {
  "責務": "L2係数 l2 が有限かつ0以上かを確かめる",
  "処理": ["1: 有限かつ0以上かを判定する", "2: 違えば例外を送出する"],
  "引数": {"l2": "L2係数"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "l2 が非有限または負なら std::invalid_argument"
} */
void require_l2(const double l2) {
    if (!std::isfinite(l2) || l2 < 0.0)
        throw std::invalid_argument("l2 must be finite and non-negative");
}

/* {
  "責務": "ベクトルの全要素が有限で、重みと同じ長さかを確かめる",
  "処理": ["1: 長さを重みと比べる", "2: 各要素が有限かを判定する"],
  "引数": {"values": "検査するベクトル", "size": "期待する長さ", "name": "例外文に出す名前"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "長さが違う、または要素が非有限なら std::invalid_argument"
} */
void require_vector(std::span<const double> values, const std::size_t size, const std::string& name) {
    if (values.size() != size)
        throw std::invalid_argument(name + " must have the same length as weights");
    for (const double value : values)
        require_finite(value, name);
}

/* {
  "責務": "代替手と教師手の線形評価の差 V(a) - V(a*) を求める",
  "処理": ["1: 両特徴の長さと値を検証する", "2: w・phi_a - w・phi_t を返す"],
  "引数": {"weights": "重み", "teacher_features": "教師手の特徴", "alternative_features": "代替手の特徴"},
  "戻り値": "V(a) - V(a*)",
  "副作用": "なし",
  "エラー": "入力が不正なら std::invalid_argument"
} */
double value_difference(std::span<const double> weights, std::span<const double> teacher_features,
                        std::span<const double> alternative_features) {
    require_vector(teacher_features, weights.size(), "teacher_features");
    require_vector(alternative_features, weights.size(), "alternative_features");
    return linear_evaluate(weights, alternative_features) - linear_evaluate(weights, teacher_features);
}

} // namespace

double softplus(const double x) {
    require_finite(x, "x");
    /* 大きい正の値では exp の溢れを避けるため、x + log1p(exp(-x)) と等価な式を使う。 */
    if (x > 0.0)
        return x + std::log1p(std::exp(-x));
    return std::log1p(std::exp(x));
}

double sigmoid(const double x) {
    require_finite(x, "x");
    /* 負の値では exp(x) だけを使い、溢れを避ける。 */
    if (x >= 0.0)
        return 1.0 / (1.0 + std::exp(-x));
    const double e = std::exp(x);
    return e / (1.0 + e);
}

double pairwise_ranking_loss(const double teacher_value, const double alternative_value, const double tau) {
    require_finite(teacher_value, "teacher_value");
    require_finite(alternative_value, "alternative_value");
    require_tau(tau);
    return softplus((alternative_value - teacher_value) / tau);
}

double pairwise_slope(const double teacher_value, const double alternative_value, const double tau) {
    require_finite(teacher_value, "teacher_value");
    require_finite(alternative_value, "alternative_value");
    require_tau(tau);
    return sigmoid((alternative_value - teacher_value) / tau) / tau;
}

double linear_evaluate(std::span<const double> weights, std::span<const double> features) {
    if (weights.size() != features.size())
        throw std::invalid_argument("features must have the same length as weights");
    double sum = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        require_finite(weights[i], "weights");
        require_finite(features[i], "features");
        sum += weights[i] * features[i];
    }
    return sum;
}

double pairwise_objective(std::span<const double> weights, std::span<const double> teacher_features,
                          std::span<const double> alternative_features, const double tau, const double l2) {
    require_tau(tau);
    require_l2(l2);
    const double difference = value_difference(weights, teacher_features, alternative_features);
    double squared_norm = 0.0;
    for (const double weight : weights)
        squared_norm += weight * weight;
    return softplus(difference / tau) + 0.5 * l2 * squared_norm;
}

std::vector<double> pairwise_weight_gradient(std::span<const double> weights, std::span<const double> teacher_features,
                                             std::span<const double> alternative_features, const double tau,
                                             const double l2) {
    require_tau(tau);
    require_l2(l2);
    const double difference = value_difference(weights, teacher_features, alternative_features);
    /* d softplus(d/tau) / dw = sigmoid(d/tau) / tau * (phi_a - phi_t) を使う。 */
    const double scale = sigmoid(difference / tau) / tau;
    std::vector<double> gradient(weights.size());
    for (std::size_t i = 0; i < weights.size(); ++i)
        gradient[i] = scale * (alternative_features[i] - teacher_features[i]) + l2 * weights[i];
    return gradient;
}

} // namespace kadoka::bonanza_ranking
