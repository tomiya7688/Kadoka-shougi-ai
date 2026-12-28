#include "kadoka/merry_slime/fixed_router.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::merry_slime {

namespace {

// {
//   責務: [is_finite_non_negative: 値が有限かつ0以上かを判定する],
//   処理: [1: 値が有限で0以上なら真を返す],
//   引数: [value: 判定する値],
//   戻り値: [ok: 有限かつ0以上なら真],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_finite_non_negative(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

// {
//   責務: [validate_config: 固定ルールの閾値が有限・非負であることを確かめる],
//   処理: [1: 利用可能時間の下限と僅差の閾値を検査する] [2: 不正なら例外を送出する],
//   引数: [config: 検査する閾値],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [閾値が有限でない、または負の場合 invalid_argument]
// }
void validate_config(const FixedRouterConfig& config) {
    if (!is_finite_non_negative(config.min_available_ms))
        throw std::invalid_argument("fixed router: min_available_ms must be finite and non-negative");
    if (!is_finite_non_negative(config.close_gap_threshold))
        throw std::invalid_argument("fixed router: close_gap_threshold must be finite and non-negative");
}

// {
//   責務: [validate_diagnosis: 局面診断の数値が有限・非負であることを確かめる],
//   処理: [1: 利用可能時間を検査する] [2: 上位差が有るなら有限・非負かを検査する] [3: 不正なら例外を送出する],
//   引数: [diagnosis: 検査する局面診断],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [利用可能時間・上位差が有限でない、または負の場合 invalid_argument]
// }
void validate_diagnosis(const PositionDiagnosis& diagnosis) {
    if (!is_finite_non_negative(diagnosis.available_ms))
        throw std::invalid_argument("fixed router: available_ms must be finite and non-negative");
    if (diagnosis.top_gap && !is_finite_non_negative(*diagnosis.top_gap))
        throw std::invalid_argument("fixed router: top_gap must be finite and non-negative");
}

} // namespace

// {
//   責務: [route_fixed: 局面診断と設定された閾値から、追加計算の要否を固定ルールで決める],
//   処理: [1: 閾値と診断値を検査する] [2: 強制・証明・時間・未知・僅差・明確の順に判定し、最初に当たった理由を返す],
//   引数: [diagnosis: 局面診断の観測値] [config: 固定ルールの閾値],
//   戻り値: [decision: 追加計算の決定と理由],
//   副作用: [なし],
//   エラー: [閾値・診断値が有限でない、または負の場合は invalid_argument]
// }
RouteDecision route_fixed(const PositionDiagnosis& diagnosis, const FixedRouterConfig& config) {
    validate_config(config);
    validate_diagnosis(diagnosis);

    if (diagnosis.forced)
        return {RouteAction::SkipExtra, RouteReason::Forced};
    if (diagnosis.proof_found)
        return {RouteAction::SkipExtra, RouteReason::ProofFound};
    if (diagnosis.available_ms < config.min_available_ms)
        return {RouteAction::SkipExtra, RouteReason::InsufficientTime};
    if (!diagnosis.top_gap)
        return {RouteAction::CallExtra, RouteReason::UnknownGap};
    if (*diagnosis.top_gap <= config.close_gap_threshold)
        return {RouteAction::CallExtra, RouteReason::CloseGap};
    return {RouteAction::SkipExtra, RouteReason::ClearGap};
}

} // namespace kadoka::merry_slime
