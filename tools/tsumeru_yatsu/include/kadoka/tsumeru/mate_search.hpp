#pragma once

#include "kadoka/position.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"

namespace kadoka::tsumeru {

// {
//   責務: [prove_mate: 局面の手番側（攻め側）の詰みを、王手候補と受け側の全合法応手による AND/OR 証明で、予算内に判定する],
//   処理: [
//     1: 攻め側の節点では、合法手のうち相手玉に王手をかける手だけを候補にする（非王手の脅威は後続段階）,
//     2: 受け側の節点では、Core の合法手生成が返す全応手を列挙する（合法性は generate_legal_moves が保証する）,
//     3: 各節点で予算（ノード数・深さ）を確かめ、超過は Unknown と理由つきで返す,
//     4: 同じ局面・同じ残り深さの証明済み・不詰の結果は置換表から再利用する（不明は保存しない）,
//     5: 子の結果は attacker_node / defender_node で合成する
//   ],
//   引数: [position: 攻め側が手番の局面（履歴は見ない。千日手は #217 の後続で扱う）], [budget: ノード予算と深さ上限]
//   戻り値: [MateProof: 証明・不詰・不明と理由、使ったノード数。mate_length は attacker_node / defender_node の半手数]
//   エラー: [std::invalid_argument: budget.max_depth が負の場合]
//   補足: [証明済みの勝ちだけを表す。推定攻撃力は含まない。局面の手番が攻め側に固定されるため、攻守の役割は呼び出し側が決める]
// }
MateProof prove_mate(const shogi::Position& position, const SearchBudget& budget);

} // namespace kadoka::tsumeru
