#include "kadoka/akizawa/decision_terms.hpp"

#include <algorithm>

namespace kadoka::akizawa {

namespace {

// {
//   責務: [non_negative: 項の値を0以上に揃える],
//   引数: [value: 項の値],
//   戻り値: [0以上の値。負なら0],
//   副作用: [なし],
//   エラー: [なし]
// }
int non_negative(int value) noexcept {
    return std::max(0, value);
}

} // namespace

// {
//   責務: [unbox_value: 箱から出る手の判断値を UnboxValue の式で計算する],
//   処理: [1: 正の項（生存・逃走升・守備駒の活性化・反撃）を足す] [2: 損失の項（直後の安全性・手数）を引く],
//   引数: [terms: 6つの項の値],
//   戻り値: [UnboxValue。大きいほど箱から出る価値が高い],
//   副作用: [なし],
//   エラー: [なし]
// }
int unbox_value(const UnboxTerms& terms) noexcept {
    const int gains =
        terms.survival_gain + terms.escape_volume_gain + terms.defender_activation + terms.counterattack_gain;
    const int losses = terms.immediate_safety_loss + terms.tempo_cost;
    return gains - losses;
}

// {
//   責務: [defender_lock_cost: 守備駒の固定コスト DefenderLockCost を4つの項の和で計算する],
//   処理: [1: 各項を0以上に揃える] [2: 4つの項を足す],
//   引数: [terms: 4つの損失の項],
//   戻り値: [DefenderLockCost。0以上で、大きいほど守備駒が固定されて損失が大きい],
//   副作用: [なし],
//   エラー: [なし]
// }
int defender_lock_cost(const DefenderLockTerms& terms) noexcept {
    return non_negative(terms.lost_attack_options) + non_negative(terms.lost_redeployment) +
           non_negative(terms.congestion) + non_negative(terms.future_escape_obstruction);
}

} // namespace kadoka::akizawa
