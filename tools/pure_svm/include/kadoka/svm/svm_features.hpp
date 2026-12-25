#pragma once

#include "kadoka/position.hpp"

#include <vector>

namespace kadoka::shogi::svm {

/*
{
  "責務": { "extract_board_features": "局面を手番視点の固定盤面特徴 pure_svm_board_v1 に写す" },
  "処理": [
    "盤面の 81 マスを 1 行 9 マスずつ、列の番号が小さい順に並べる（添字 = (rank - 1) * 9 + (file - 1)）",
    "各マスは駒種の番号 1 から 14 を、手番側の駒なら正、相手の駒なら負で書く。空きは 0",
    "その後に手番側の持ち駒 7 種（歩・香・桂・銀・金・角・飛）を書き、続けて相手側の持ち駒 7 種を書く",
    "持ち駒の数は個数をそのまま書く"
  ],
  "引数": { "position": "特徴を取る局面。手番は side_to_move で判定する" },
  "戻り値": { "features": "次元 kBoardFeatureDimension（95）の実数列" },
  "副作用": { "状態": "なし" },
  "補足": [
    "手番を視点に統一するため、同じ盤を手番だけ変えると全マスの符号と持ち駒の並びが入れ替わる",
    "v1 は駒の符号付き番号を 1 列で表す線形向けの基礎特徴。表現の改善は別の preset とする（#479）"
  ]
}
*/
std::vector<double> extract_board_features(const Position& position);

} // namespace kadoka::shogi::svm
