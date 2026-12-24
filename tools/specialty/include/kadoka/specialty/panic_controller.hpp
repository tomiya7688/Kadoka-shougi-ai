#pragma once

// {
//   責務: [FearState の Panic mode 判定から、決定的な防御方針 PanicPolicy を求める v0 を提供する],
//   依存: [fear_state]
// }

#include "kadoka/specialty/fear_state.hpp"

namespace kadoka::specialty {

// v0 の仮の値。設計確認が必要（panic 時の安全重み倍率）
inline constexpr double kPanicSafetyWeightMultiplier = 1.5;
// v0 の仮の値。設計確認が必要（panic 時の追加の逃げ候補数）
inline constexpr int kPanicExtraEscapeCandidates = 2;
// v0 の仮の値。設計確認が必要（panic 時の探索延長の手数）
inline constexpr int kPanicSearchExtensionPlies = 1;
// v0 の仮の値。設計確認が必要（panic 時の単純化ボーナス）
inline constexpr double kPanicSimplificationBonus = 0.1;

// {
//   責務: [PanicPolicy: Panic mode の有無に応じて決まる防御方針の値をまとめる],
//   フィールド: [safety_weight_multiplier: 安全重みの倍率（非 panic 時は 1.0）]
//              [extra_escape_candidates: 追加で調べる逃げ候補数（非 panic 時は 0）]
//              [search_extension_plies: 探索延長の手数（非 panic 時は 0）]
//              [simplification_bonus: 単純化への加点（非 panic 時は 0.0）]
// }
struct PanicPolicy {
    // 安全重みの倍率（panic 時は kPanicSafetyWeightMultiplier、それ以外は 1.0）
    double safety_weight_multiplier = 1.0;
    // 追加の逃げ候補数（panic 時は kPanicExtraEscapeCandidates、それ以外は 0）
    int extra_escape_candidates = 0;
    // 探索延長の手数（panic 時は kPanicSearchExtensionPlies、それ以外は 0）
    int search_extension_plies = 0;
    // 単純化への加点（panic 時は kPanicSimplificationBonus、それ以外は 0.0）
    double simplification_bonus = 0.0;

    // 既定の比較を使う（決定性の検査に使う）
    friend bool operator==(const PanicPolicy&, const PanicPolicy&) = default;
};

// {
//   責務: [panic_controller_v0: FearState の panic 判定から PanicPolicy を決定的に求める],
//   処理: [1: state.panic が true なら panic 時の定数を入れた PanicPolicy を作る] [2: false なら既定値（非 panic）の PanicPolicy を作る] [3: 乱数は使わず、同じ入力には同じ出力を返す],
//   引数: [state: 応手評価から求めた恐れの状態（panic 判定は state.panic をそのまま使う）],
//   戻り値: [policy: Panic mode に応じた防御方針],
//   副作用: [なし],
//   エラー: [なし（入力の検査は FearState の生成時に済んでいる前提）]
// }
[[nodiscard]] PanicPolicy panic_controller_v0(const FearState& state);

} // namespace kadoka::specialty
