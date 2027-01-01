#include "kadoka/mahiru/distribution.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::mahiru {
namespace {

// 合計確率の許容差
constexpr double kSumTolerance = 1e-9;
// 累積確率を分位点と比べるときの丸め誤差の許容差
constexpr double kCumulativeTolerance = 1e-12;

/*
{
  "責務": { "require_finite": "値が有限実数であることを確認する" },
  "処理": ["1: 有限でなければ std::invalid_argument を投げる"],
  "引数": {
    "value": "検査する値",
    "name": "エラーメッセージに出す名前"
  },
  "戻り値": "なし"
}
*/
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " は有限値である必要があります");
}

/*
{
  "責務": { "require_alpha": "尾部確率 alpha が (0, 1] にあるかを確認する" },
  "処理": ["1: 有限かつ 0 < alpha <= 1 でなければ例外にする"],
  "引数": { "alpha": "検査する尾部確率" },
  "戻り値": "なし"
}
*/
void require_alpha(const double alpha) {
    require_finite(alpha, "alpha");
    if (alpha <= 0.0 || alpha > 1.0)
        throw std::invalid_argument("alpha は (0, 1] の範囲である必要があります");
}

/*
{
  "責務": { "require_q": "分位点の確率 q が (0, 1] にあるかを確認する" },
  "処理": ["1: 有限かつ 0 < q <= 1 でなければ例外にする"],
  "引数": { "q": "検査する確率" },
  "戻り値": "なし"
}
*/
void require_q(const double q) {
    require_finite(q, "q");
    if (q <= 0.0 || q > 1.0)
        throw std::invalid_argument("q は (0, 1] の範囲である必要があります");
}

} // namespace

OutcomeDistribution make_outcome_distribution(std::vector<double> support, std::vector<double> probabilities) {
    OutcomeDistribution distribution{std::move(support), std::move(probabilities)};
    validate_distribution(distribution);
    return distribution;
}

void validate_distribution(const OutcomeDistribution& distribution) {
    if (distribution.support.size() < 2)
        throw std::invalid_argument("支持点は2点以上必要です");
    if (distribution.support.size() != distribution.probabilities.size())
        throw std::invalid_argument("支持点と確率の数が一致しません");
    double sum = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        const double value = distribution.support[i];
        const double probability = distribution.probabilities[i];
        require_finite(value, "支持点");
        require_finite(probability, "確率");
        if (value < -1.0 || value > 1.0)
            throw std::invalid_argument("支持点は [-1, 1] の範囲である必要があります");
        if (i > 0 && !(distribution.support[i - 1] < value))
            throw std::invalid_argument("支持点は昇順で重複なしである必要があります");
        if (probability < 0.0)
            throw std::invalid_argument("確率は0以上である必要があります");
        sum += probability;
    }
    if (std::fabs(sum - 1.0) > kSumTolerance)
        throw std::invalid_argument("確率の合計は1である必要があります");
}

std::vector<double> uniform_support(const std::size_t bins) {
    if (bins < 2)
        throw std::invalid_argument("ビン数は2以上である必要があります");
    std::vector<double> support(bins);
    for (std::size_t i = 0; i < bins; ++i)
        support[i] = -1.0 + 2.0 * (static_cast<double>(i) + 0.5) / static_cast<double>(bins);
    return support;
}

double expected_value(const OutcomeDistribution& distribution) {
    validate_distribution(distribution);
    double acc = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i)
        acc += distribution.probabilities[i] * distribution.support[i];
    return acc;
}

double win_probability(const OutcomeDistribution& distribution) {
    validate_distribution(distribution);
    double acc = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        if (distribution.support[i] > 0.0)
            acc += distribution.probabilities[i];
    }
    return acc;
}

double variance(const OutcomeDistribution& distribution) {
    const double mean = expected_value(distribution);
    double acc = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        const double diff = distribution.support[i] - mean;
        acc += distribution.probabilities[i] * diff * diff;
    }
    return acc;
}

double probability_at_most(const OutcomeDistribution& distribution, const double level) {
    validate_distribution(distribution);
    require_finite(level, "level");
    double acc = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        if (distribution.support[i] <= level)
            acc += distribution.probabilities[i];
    }
    return acc;
}

double probability_at_least(const OutcomeDistribution& distribution, const double level) {
    validate_distribution(distribution);
    require_finite(level, "level");
    double acc = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        if (distribution.support[i] >= level)
            acc += distribution.probabilities[i];
    }
    return acc;
}

double cvar_lower(const OutcomeDistribution& distribution, const double alpha) {
    validate_distribution(distribution);
    require_alpha(alpha);
    double remaining = alpha;
    double acc = 0.0;
    for (std::size_t i = 0; i < distribution.support.size() && remaining > 0.0; ++i) {
        const double take = std::min(distribution.probabilities[i], remaining);
        acc += take * distribution.support[i];
        remaining -= take;
    }
    return acc / alpha;
}

double cvar_upper(const OutcomeDistribution& distribution, const double alpha) {
    validate_distribution(distribution);
    require_alpha(alpha);
    const std::size_t n = distribution.support.size();
    double remaining = alpha;
    double acc = 0.0;
    for (std::size_t k = 0; k < n && remaining > 0.0; ++k) {
        const std::size_t i = n - 1 - k;
        const double take = std::min(distribution.probabilities[i], remaining);
        acc += take * distribution.support[i];
        remaining -= take;
    }
    return acc / alpha;
}

double quantile_value(const OutcomeDistribution& distribution, const double q) {
    validate_distribution(distribution);
    require_q(q);
    double cumulative = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        cumulative += distribution.probabilities[i];
        if (cumulative + kCumulativeTolerance >= q)
            return distribution.support[i];
    }
    return distribution.support.back();
}

double normalized_entropy(const OutcomeDistribution& distribution) {
    validate_distribution(distribution);
    double acc = 0.0;
    for (const double p : distribution.probabilities) {
        if (p > 0.0)
            acc -= p * std::log(p);
    }
    return acc / std::log(static_cast<double>(distribution.support.size()));
}

DistributionMetrics measure_distribution(const OutcomeDistribution& distribution, const DistributionLevels& levels,
                                         const double tail_alpha) {
    validate_distribution(distribution);
    require_finite(levels.downside_level, "downside_level");
    require_finite(levels.upside_level, "upside_level");
    require_alpha(tail_alpha);
    DistributionMetrics metrics;
    metrics.expected_value = expected_value(distribution);
    metrics.win_probability = win_probability(distribution);
    metrics.variance = variance(distribution);
    metrics.downside_probability = probability_at_most(distribution, levels.downside_level);
    metrics.comeback_probability = probability_at_least(distribution, levels.upside_level);
    metrics.cvar_lower = cvar_lower(distribution, tail_alpha);
    metrics.cvar_upper = cvar_upper(distribution, tail_alpha);
    metrics.entropy = normalized_entropy(distribution);
    return metrics;
}

} // namespace kadoka::mahiru
