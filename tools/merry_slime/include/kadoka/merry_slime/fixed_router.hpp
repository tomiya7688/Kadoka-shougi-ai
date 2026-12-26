#pragma once

// {
//   責務: [賢者メリースライムの固定 rule の router（FixedRouter）を提供する。局面診断の観測値（証明・強制手・利用可能時間・点推定の上位差）から、追加の専門AIを呼ぶか否かを決める。学習 router や反実仮想の教師は含まない（Issue #443）],
//   依存: [kadoka/merry_slime/position_diagnosis.hpp（PositionDiagnosis）] [標準ライブラリのみ],
//   補足: [閾値（利用可能時間の下限・明確な上位差）は持たない既定値を置かず、呼び出し側が設定する。値は仮の値（#443）で、実測で定める。学習 router（#435）と反実仮想の教師は未実装（依存: #435）]
// }

#include "kadoka/merry_slime/position_diagnosis.hpp"

namespace kadoka::merry_slime {

// {
//   責務: [FixedRouterRule: 固定 rule の閾値を保持する],
//   フィールド: [min_available_ms: 追加の専門AIを呼ぶのに必要な利用可能時間の下限（ミリ秒、0以上の有限値）]
//              [clear_gap: 上位2手の差がこの値以上なら、着手は明確として追加の専門AIを呼ばない（基準尺度の単位、0以上の有限値）]
//   補足: [両方の値は仮の値（#443）。既定値は持たず、呼び出し側が必ず設定する]
// }
struct FixedRouterRule {
    double min_available_ms;
    double clear_gap;
};

// {
//   責務: [RouteReason: 固定 rule の判定理由を表す（判定の順に対応する）],
//   値: [forced_move: 合法手が1手以下のため、追加計算は不要] [proven: 検証済みの証明があるため、追加計算は不要]
//       [insufficient_time: 利用可能時間が下限に満たないため、追加計算は呼ばない]
//       [unknown_gap: 点推定の上位2手が揃わず、差が分からないため、追加の専門AIを呼ぶ]
//       [clear_gap: 上位差が明確なため、追加計算は不要] [close_gap: 上位差が小さく、追加の専門AIを呼ぶ]
// }
enum class RouteReason {
    forced_move,
    proven,
    insufficient_time,
    unknown_gap,
    clear_gap,
    close_gap,
};

// {
//   責務: [RouteDecision: 固定 rule の判定結果（追加の専門AIを呼ぶか否かと理由）を保持する],
//   フィールド: [call_extra_experts: 追加の専門AIを呼ぶか] [reason: 判定の理由]
// }
struct RouteDecision {
    bool call_extra_experts;
    RouteReason reason;
};

// {
//   責務: [route_fixed_rule: 局面の観測値と固定 rule から、追加の専門AIを呼ぶか否かを決める],
//   処理: [1: 閾値が有限・非負であることを確かめる] [2: 合法手が1手以下なら追加計算を呼ばない]
//         [3: 検証済みの証明があれば追加計算を呼ばない] [4: 利用可能時間が下限未満なら呼ばない]
//         [5: 上位差が無ければ呼ぶ（差が分からないため）] [6: 上位差が clear_gap 以上なら呼ばない、未満なら呼ぶ],
//   引数: [diagnosis: 局面の観測値] [rule: 固定 rule の閾値],
//   戻り値: [decision: 追加の専門AIを呼ぶか否かと理由],
//   副作用: [なし],
//   エラー: [閾値が非有限または負の時は invalid_argument]
// }
[[nodiscard]] RouteDecision route_fixed_rule(const PositionDiagnosis& diagnosis, const FixedRouterRule& rule);

} // namespace kadoka::merry_slime
