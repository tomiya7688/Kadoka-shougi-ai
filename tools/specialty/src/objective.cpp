#include "kadoka/specialty/objective.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::specialty {

// {
//   責務: [validate_objective_result: 評価結果の範囲と有限性を検査する],
//   処理: [1: score を検査する] [2: confidence を検査する] [3: metrics を検査する],
//   引数: [result: 検査する評価結果],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [範囲外・非有限・空の項目名は invalid_argument]
// }
void validate_objective_result(const ObjectiveResult& result) {
    // NaN は比較で偽になるため、有限性を先に確かめる
    if (!std::isfinite(result.score) || result.score < -1.0 || result.score > 1.0)
        throw std::invalid_argument("objective score must be finite and within [-1, 1]");
    if (!std::isfinite(result.confidence) || result.confidence < 0.0 || result.confidence > 1.0)
        throw std::invalid_argument("objective confidence must be finite and within [0, 1]");
    for (const Metric& metric : result.metrics) {
        if (metric.key.empty())
            throw std::invalid_argument("objective metric key must not be empty");
        if (!std::isfinite(metric.value))
            throw std::invalid_argument("objective metric value must be finite");
    }
}

} // namespace kadoka::specialty
