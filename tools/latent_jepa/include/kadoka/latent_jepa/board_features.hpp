#pragma once

/* {
  "責務": {"board_features": "Core の局面と合法手を、潜在予測器の観測・行動の固定長特徴量へ変換する adapter を提供する"},
  "依存": ["kadoka_shogi_core（Position, Move）"],
  "補足": [
    "変換は特徴を作るだけで、合法性・終局・履歴の判定は Core が担当する",
    "特徴の次元は kBoardObservationDim と kBoardActionDim に固定する"
  ]
} */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::latent_jepa {

/* {
  "責務": {"kBoardObservationDim": "局面の観測特徴の次元（盤 81 マス × 29 チャネル + 持ち駒 14 + 手番 1）"},
  "補足": [
    "マスごとのチャネルは 0 が空、1..14 が先手の駒種（歩〜竜）、15..28 が後手の駒種",
    "持ち駒は先手7種・後手7種（歩・香・桂・銀・金・角・飛）の枚数を 18 で割った値"
  ]
} */
inline constexpr std::size_t kBoardObservationDim = 81 * 29 + 14 + 1;

/* {
  "責務": {"kBoardActionDim": "合法手の行動特徴の次元（移動元 81 + 移動先 81 + 打つ駒種 7 + 成り 1）"},
  "補足": ["打ちの手は移動元の 81 を 0 にし、打つ駒種を one-hot で示す"]
} */
inline constexpr std::size_t kBoardActionDim = 81 + 81 + 7 + 1;

/* {
  "責務": {"encode_position": "局面を観測特徴（長さ kBoardObservationDim）に変換する"},
  "処理": ["盤の各マスを空または駒種・手番色の one-hot にする", "持ち駒の枚数を 18 で割って連結する", "手番を 0（先手）か 1（後手）で連結する"],
  "引数": {"position": "変換する局面（読み取りのみ）"},
  "戻り値": {"features": "観測特徴。要素は [0, 1] の有限値"},
  "例外": "なし"
} */
std::vector<double> encode_position(const shogi::Position& position);

/* {
  "責務": {"encode_move": "合法手を行動特徴（長さ kBoardActionDim）に変換する"},
  "処理": ["移動元（打ちは除く）と移動先を one-hot にする", "打つ駒種（歩〜飛）を one-hot にする", "成りを 0 か 1 で入れる"],
  "引数": {"move": "変換する手。合法性は呼び出し側が Core で確かめている前提"},
  "戻り値": {"features": "行動特徴"},
  "例外": {"std::invalid_argument": "移動先・移動元が盤外、または打つ駒種が歩〜飛の範囲外のとき"}
} */
std::vector<double> encode_move(const shogi::Move& move);

} // namespace kadoka::latent_jepa
