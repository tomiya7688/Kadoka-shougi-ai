#include "kadoka/reevaluation/uncertainty.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <stdexcept>

namespace kadoka::reevaluation {

namespace {

/*
{
  "責務": "require_finite: 値が有限であることを検証する",
  "引数": ["value: 検証する値", "message: 失敗時の説明"],
  "戻り値": "なし",
  "エラー": "非有限なら std::invalid_argument"
}
*/
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

} // namespace

double normalized_entropy(const std::vector<double>& probabilities) {
    if (probabilities.size() < 2)
        throw std::invalid_argument("entropy needs at least two choices");
    double total = 0.0;
    for (const double p : probabilities) {
        require_finite(p, "probability must be finite");
        if (p < 0.0)
            throw std::invalid_argument("probability must not be negative");
        total += p;
    }
    if (std::fabs(total - 1.0) > 1e-9)
        throw std::invalid_argument("probabilities must sum to 1");
    double entropy = 0.0;
    for (const double p : probabilities) {
        if (p > 0.0)
            entropy -= p * std::log(p);
    }
    const double normalized = entropy / std::log(static_cast<double>(probabilities.size()));
    /* 丸め誤差で範囲外に出た値だけを端へ寄せる。 */
    return std::clamp(normalized, 0.0, 1.0);
}

double action_disagreement(const std::vector<std::string>& actions) {
    if (actions.empty())
        throw std::invalid_argument("action disagreement needs at least one action");
    std::map<std::string, std::size_t> counts;
    std::size_t most = 0;
    for (const std::string& action : actions) {
        const std::size_t count = ++counts[action];
        most = std::max(most, count);
    }
    const double total = static_cast<double>(actions.size());
    return 1.0 - static_cast<double>(most) / total;
}

double value_disagreement(const std::vector<double>& values, const double scale) {
    if (values.empty())
        throw std::invalid_argument("value disagreement needs at least one value");
    require_finite(scale, "scale must be finite");
    if (scale <= 0.0)
        throw std::invalid_argument("scale must be positive");
    for (const double value : values)
        require_finite(value, "value must be finite");
    const double count = static_cast<double>(values.size());
    double mean = 0.0;
    for (const double value : values)
        mean += value;
    mean /= count;
    double squared = 0.0;
    for (const double value : values)
        squared += (value - mean) * (value - mean);
    const double deviation = std::sqrt(squared / count);
    return deviation / (deviation + scale);
}

double margin_uncertainty(const double gap, const double scale) {
    require_finite(gap, "gap must be finite");
    require_finite(scale, "scale must be finite");
    if (gap < 0.0)
        throw std::invalid_argument("gap must not be negative");
    if (scale <= 0.0)
        throw std::invalid_argument("scale must be positive");
    return scale / (gap + scale);
}

double source_reliability_weight(const double rating_deviation, const double reference_deviation) {
    require_finite(rating_deviation, "rating deviation must be finite");
    require_finite(reference_deviation, "reference deviation must be finite");
    if (rating_deviation < 0.0)
        throw std::invalid_argument("rating deviation must not be negative");
    if (reference_deviation <= 0.0)
        throw std::invalid_argument("reference deviation must be positive");
    return reference_deviation / (reference_deviation + rating_deviation);
}

} // namespace kadoka::reevaluation
