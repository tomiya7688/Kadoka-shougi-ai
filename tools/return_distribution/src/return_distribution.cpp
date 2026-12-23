#include "kadoka/return_distribution/return_distribution.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace kadoka::return_distribution {
namespace {

// 確率の合計が1であることを確かめるときに許す誤差。
constexpr double kSumTolerance = 1e-9;

/* {
  "責務": "require_finite_values: 値の列が全て有限であることを確かめる",
  "処理": "1: 各値の有限性を検証する",
  "引数": "values: 検査する値の列",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "非有限の値があれば invalid_argument"
} */
void require_finite_values(std::span<const double> values) {
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument("value must be finite");
    }
}

/* {
  "責務": "require_probability_sum: 確率の列が非負・有限で合計1かを確かめる",
  "処理": "1: 各確率が有限で0以上かを確かめる 2: 合計が1に許容誤差内で一致するかを確かめる",
  "引数": "probabilities: 確率の列",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "負・非有限の確率や合計が1でない場合は invalid_argument"
} */
void require_probability_sum(std::span<const double> probabilities) {
    double total = 0.0;
    for (const double probability : probabilities) {
        if (!std::isfinite(probability) || probability < 0.0)
            throw std::invalid_argument("probability must be finite and non-negative");
        total += probability;
    }
    if (std::abs(total - 1.0) > kSumTolerance)
        throw std::invalid_argument("probabilities must sum to 1");
}

} // namespace

void validate_distribution(const ReturnDistribution& distribution) {
    if (distribution.support.empty())
        throw std::invalid_argument("distribution must not be empty");
    if (distribution.support.size() != distribution.probabilities.size())
        throw std::invalid_argument("support and probabilities must have the same length");
    require_finite_values(distribution.support);
    require_probability_sum(distribution.probabilities);
}

ReturnDistribution make_win_draw_loss(const double win, const double draw, const double loss) {
    ReturnDistribution distribution{{1.0, 0.0, -1.0}, {win, draw, loss}};
    validate_distribution(distribution);
    return distribution;
}

double mean(const ReturnDistribution& distribution) {
    validate_distribution(distribution);
    double total = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i)
        total += distribution.probabilities[i] * distribution.support[i];
    return total;
}

double variance(const ReturnDistribution& distribution) {
    const double center = mean(distribution);
    double total = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        const double deviation = distribution.support[i] - center;
        total += distribution.probabilities[i] * deviation * deviation;
    }
    return total;
}

ReturnDistribution mix(std::span<const ReturnDistribution> components, std::span<const double> weights) {
    if (components.empty())
        throw std::invalid_argument("components must not be empty");
    if (components.size() != weights.size())
        throw std::invalid_argument("components and weights must have the same length");
    require_finite_values(weights);
    for (const double weight : weights) {
        if (weight < 0.0)
            throw std::invalid_argument("weight must be non-negative");
    }
    require_probability_sum(weights);

    const std::vector<double>& support = components.front().support;
    ReturnDistribution mixed{support, std::vector<double>(support.size(), 0.0)};
    for (std::size_t k = 0; k < components.size(); ++k) {
        validate_distribution(components[k]);
        if (components[k].support != support)
            throw std::invalid_argument("all components must share the same support");
        for (std::size_t i = 0; i < support.size(); ++i)
            mixed.probabilities[i] += weights[k] * components[k].probabilities[i];
    }
    validate_distribution(mixed);
    return mixed;
}

} // namespace kadoka::return_distribution
