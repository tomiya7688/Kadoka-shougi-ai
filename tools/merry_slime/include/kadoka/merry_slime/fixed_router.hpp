#pragma once

// {
//   責務: [賢者メリースライムの固定ルール router（route_fixed）を提供する。局面診断の観測値から、追加の専門AIを呼ぶか否かを、設定された閾値で決める純粋関数（Issue #443）],
//   依存: [kadoka/merry_slime/position_diagnosis.hpp（PositionDiagnosis）] [標準ライブラリのみ],
//   補足: [第1段階の固定ルール。閾値は呼び出し側が設定として与え、この関数は既定値を持たない（根拠の無い数値を置かないため）。学習 router・反実仮想評価・費用の計上は含まない]
// }

#include "kadoka/merry_slime/position_diagnosis.hpp"

namespace kadoka::merry_slime {

// {
//   責務: [FixedRouterConfig: 固定ルール router の閾値を保持する。既定値は持たない],
//   フィールド: [min_available_ms: この時間未満の利用可能時間では追加計算をしない（ミリ秒、0以上の有限値）]
//              [close_gap_threshold: 上位2手の差がこの値以下なら僅差とみなし追加計算をする（基準尺度の単位、0以上の有限値）]
// }
struct FixedRouterConfig {
    double min_available_ms;
    double close_gap_threshold;
};

// {
//   責務: [RouteAction: 追加計算の決定を表す],
//   補足: [SkipExtra は追加の専門AIを呼ばず、1次評価の結果で確定する。CallExtra は追加の専門AIを呼ぶ候補にする]
// }
enum class RouteAction {
    SkipExtra,
    CallExtra,
};

// {
//   責務: [RouteReason: 決定の理由を表す。判定の順序（強制・証明・時間・未知・僅差・明確）どおりに1つだけ選ばれる],
//   補足: [Forced: 合法手が1手以下。ProofFound: 検証済みの証明がある。InsufficientTime: 利用可能時間が不足。UnknownGap: 点推定の上位差が無い。CloseGap: 僅差。ClearGap: 明確な差]
// }
enum class RouteReason {
    Forced,
    ProofFound,
    InsufficientTime,
    UnknownGap,
    CloseGap,
    ClearGap,
};

// {
//   責務: [RouteDecision: 決定と理由を保持する],
//   フィールド: [action: 追加計算の決定] [reason: 決定の理由]
// }
struct RouteDecision {
    RouteAction action = RouteAction::SkipExtra;
    RouteReason reason = RouteReason::Forced;
};

// {
//   責務: [route_fixed: 局面診断と設定された閾値から、追加計算の要否を固定ルールで決める],
//   処理: [1: 閾値（時間・僅差）が有限・非負であることを確かめる] [2: 診断の利用可能時間が有限・非負で、上位差があれば有限・非負であることを確かめる]
//         [3: 合法手が1手以下なら SkipExtra（Forced）] [4: 検証済みの証明があれば SkipExtra（ProofFound）]
//         [5: 利用可能時間が min_available_ms 未満なら SkipExtra（InsufficientTime）] [6: 上位差が無ければ CallExtra（UnknownGap）]
//         [7: 上位差が close_gap_threshold 以下なら CallExtra（CloseGap）] [8: それ以外は SkipExtra（ClearGap）],
//   引数: [diagnosis: 局面診断の観測値] [config: 固定ルールの閾値],
//   戻り値: [decision: 追加計算の決定と理由],
//   副作用: [なし],
//   エラー: [閾値・診断値が有限でない、または負の場合は invalid_argument]
// }
[[nodiscard]] RouteDecision route_fixed(const PositionDiagnosis& diagnosis, const FixedRouterConfig& config);

} // namespace kadoka::merry_slime
