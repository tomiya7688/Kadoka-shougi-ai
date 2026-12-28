#include "kadoka/specialty/panic_controller.hpp"

namespace kadoka::specialty {

// {
//   責務: [panic_controller_v0: FearState の panic 判定から PanicPolicy を決定的に求める],
//   処理: [1: state.panic が true なら panic 時の定数を入れた PanicPolicy を作る] [2: false なら既定値（非 panic）の PanicPolicy を作る] [3: 乱数は使わず、同じ入力には同じ出力を返す],
//   引数: [state: 応手評価から求めた恐れの状態（panic 判定は state.panic をそのまま使う）],
//   戻り値: [policy: Panic mode に応じた防御方針],
//   副作用: [なし],
//   エラー: [なし（入力の検査は FearState の生成時に済んでいる前提）]
// }
PanicPolicy panic_controller_v0(const FearState& state) {
    PanicPolicy policy;
    // panic 時だけ定数で上書きし、それ以外は既定値のまま返す
    if (state.panic) {
        policy.safety_weight_multiplier = kPanicSafetyWeightMultiplier;
        policy.extra_escape_candidates = kPanicExtraEscapeCandidates;
        policy.search_extension_plies = kPanicSearchExtensionPlies;
        policy.simplification_bonus = kPanicSimplificationBonus;
    }
    return policy;
}

} // namespace kadoka::specialty
