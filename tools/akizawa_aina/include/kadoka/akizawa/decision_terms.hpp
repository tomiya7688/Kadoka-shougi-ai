#pragma once

// {
//   責務: [箱入り娘の開閉判断（UnboxValue）と守備駒の固定コスト（DefenderLockCost）の式を、項の値から計算する純粋関数を提供する],
//   依存: [なし（局面や探索に依存しない。項の値は呼び出し側が与える）]
// }

namespace kadoka::akizawa {

// {
//   責務: [UnboxTerms: 箱から出る手の判断に使う6つの項の値を保持する],
//   フィールド: [survival_gain: 生存の改善（正の項）] [escape_volume_gain: 逃走升の増加（正の項）]
//   [defender_activation: 守備駒の活性化（正の項）] [counterattack_gain: 反撃の利得（正の項）]
//   [immediate_safety_loss: 直後の安全性の損失（負の項）] [tempo_cost: 手数の損失（負の項）],
//   副作用: [なし],
//   補足: [各項は手番側の視点の値。負の項は損失の大きさとして正の値で渡す。項の値の求め方は未定義（#340 の仕様不足）]
// }
struct UnboxTerms {
    int survival_gain{0};
    int escape_volume_gain{0};
    int defender_activation{0};
    int counterattack_gain{0};
    int immediate_safety_loss{0};
    int tempo_cost{0};
};

// {
//   責務: [unbox_value: 箱から出る手の判断値を UnboxValue の式で計算する],
//   処理: [1: 正の項（生存・逃走升・守備駒の活性化・反撃）を足す] [2: 損失の項（直後の安全性・手数）を引く],
//   引数: [terms: 6つの項の値],
//   戻り値: [UnboxValue。大きいほど箱から出る価値が高い],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int unbox_value(const UnboxTerms& terms) noexcept;

// {
//   責務: [DefenderLockTerms: 守備駒が箱の一部として固定されることの損失の項を保持する],
//   フィールド: [lost_attack_options: 失われた攻撃の選択肢] [lost_redeployment: 失われた再配置] [congestion: 渋滞] [future_escape_obstruction: 将来の逃走路の妨害],
//   副作用: [なし],
//   補足: [各項は損失の大きさを表す非負の値。負の値は 0 として数える]
// }
struct DefenderLockTerms {
    int lost_attack_options{0};
    int lost_redeployment{0};
    int congestion{0};
    int future_escape_obstruction{0};
};

// {
//   責務: [defender_lock_cost: 守備駒の固定コスト DefenderLockCost を4つの項の和で計算する],
//   処理: [1: 各項を0以上に揃える] [2: 4つの項を足す],
//   引数: [terms: 4つの損失の項],
//   戻り値: [DefenderLockCost。0以上で、大きいほど守備駒が固定されて損失が大きい],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] int defender_lock_cost(const DefenderLockTerms& terms) noexcept;

} // namespace kadoka::akizawa
