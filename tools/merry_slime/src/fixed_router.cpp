#include "kadoka/merry_slime/fixed_router.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::merry_slime {
namespace {

// {
//   責務: [validate_rule: 固定 rule の閾値が有限・非負であることを検査する],
//   処理: [1: 利用可能時間の下限が有限かつ非負か確かめる] [2: 明確な上位差の閾値が有限かつ非負か確かめる],
//   引数: [rule: 固定 rule の閾値],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正な値なら invalid_argument]
// }
void validate_rule(const FixedRouterRule& rule) {
    if (!std::isfinite(rule.min_available_ms) || rule.min_available_ms < 0.0)
        throw std::invalid_argument("min_available_ms must be finite and non-negative");
    if (!std::isfinite(rule.clear_gap) || rule.clear_gap < 0.0)
        throw std::invalid_argument("clear_gap must be finite and non-negative");
}

} // namespace

// {
//   責務: [route_fixed_rule: 局面の観測値と固定 rule から、追加の専門AIを呼ぶか否かを決める],
//   処理: [1: 閾値を検査する] [2: 強制手（合法手1手以下）なら呼ばない] [3: 検証済みの証明があれば呼ばない]
//         [4: 利用可能時間が下限未満なら呼ばない] [5: 上位差が無ければ呼ぶ] [6: 上位差が閾値以上なら呼ばず、未満なら呼ぶ],
//   引数: [diagnosis: 局面の観測値] [rule: 固定 rule の閾値],
//   戻り値: [decision: 追加の専門AIを呼ぶか否かと理由],
//   副作用: [なし],
//   エラー: [閾値が非有限または負の時は invalid_argument]
// }
RouteDecision route_fixed_rule(const PositionDiagnosis& diagnosis, const FixedRouterRule& rule) {
    validate_rule(rule);

    if (diagnosis.forced)
        return {false, RouteReason::forced_move};
    if (diagnosis.proof_found)
        return {false, RouteReason::proven};
    if (diagnosis.available_ms < rule.min_available_ms)
        return {false, RouteReason::insufficient_time};
    if (!diagnosis.top_gap.has_value())
        return {true, RouteReason::unknown_gap};
    if (*diagnosis.top_gap >= rule.clear_gap)
        return {false, RouteReason::clear_gap};
    return {true, RouteReason::close_gap};
}

} // namespace kadoka::merry_slime
