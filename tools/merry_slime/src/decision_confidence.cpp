#include "kadoka/merry_slime/decision_confidence.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::merry_slime {

namespace {

// {
//   責務: [require_finite_non_negative: 値が有限かつ0以上であることを検証する],
//   引数: [value: 検証する値] [name: エラー文に出す項目名],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 有限でない、または負の場合]
// }
void require_finite_non_negative(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " は0以上の有限値が必要です");
}

// {
//   責務: [clamp01: 値を0以上1以下へ丸める],
//   引数: [value: 丸める値],
//   戻り値: [clamped: 0以上1以下の値],
//   副作用: [なし]
// }
double clamp01(const double value) {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

DecisionConfidenceResult evaluate_decision_confidence(const DecisionConfidenceInput& input) {
    if (input.min_depth < 1)
        throw std::invalid_argument("min_depth は1以上が必要です");
    if (input.completed_depth < 0 || input.stable_depths < 0 || input.pv_prefix_stable_plies < 0 ||
        input.aspiration_failures < 0)
        throw std::invalid_argument("深さ・件数は0以上が必要です");
    require_finite_non_negative(input.best_second_gap_cp, "best_second_gap_cp");
    require_finite_non_negative(input.score_volatility_cp, "score_volatility_cp");

    // 2位が同じ深さまで完了していない時は gap を使わない。片方だけ浅い比較で高い確度を作らない。
    const double gap_term = input.second_fully_completed ? clamp01(input.best_second_gap_cp / 200.0)
                                                         : 0.0; // 仮の値: 200cp で満点（Issue #16）
    const double stable_term =
        clamp01(static_cast<double>(input.stable_depths) / 3.0); // 仮の値: 3深さ連続で満点（Issue #16）
    const double pv_term =
        clamp01(static_cast<double>(input.pv_prefix_stable_plies) / 6.0); // 仮の値: 6手一致で満点（Issue #16）
    const double volatility_term = 1.0 / (1.0 + input.score_volatility_cp / 100.0); // 仮の値: 100cp で半減（Issue #16）

    double value =
        0.35 * gap_term + 0.25 * stable_term + 0.2 * pv_term + 0.2 * volatility_term; // 仮の重み（Issue #16）
    value -=
        std::min(0.3, 0.1 * static_cast<double>(input.aspiration_failures)); // 仮の減点: 1回10%、上限30%（Issue #16）
    if (input.tactical_instability)
        value -= 0.2; // 仮の減点（Issue #16）
    value = clamp01(value);

    DecisionConfidenceResult result;
    result.value = value;
    if (input.completed_depth < input.min_depth) {
        result.reason = "completed_depth が min_depth 未満";
    } else if (!input.second_fully_completed) {
        result.reason = "2位が同じ深さまで完了していない";
    } else if (input.tactical_instability) {
        result.reason = "不安定要因がある";
    } else if (input.stable_depths < 2) {
        result.reason = "連続した安定深さが2未満";
    } else if (value < 0.8) { // 仮の停止閾値（Issue #16）
        result.reason = "確度が停止閾値未満";
    } else {
        result.may_stop = true;
        result.reason = "ok";
    }
    return result;
}

} // namespace kadoka::merry_slime
