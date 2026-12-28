#pragma once

/*
{
  "責務": [
    "シーソーの左右の均衡の崩れ（盤面の重心の傾き）を測る"
  ],
  "依存": [
    "kadoka_shogi_core（局面）",
    "seesaw_policy（駒価値）"
  ]
}
*/

#include "kadoka/position.hpp"

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "BalanceReading": "盤上の駒価値の左右の偏りを表す（持駒は筋を持たないため含めない）"
  },
  "フィールド": {
    "black_imbalance・white_imbalance": "色ごとの (6-9筋の価値 - 1-4筋の価値) / 両者の和。[-1,1]、0が釣り合い",
    "imbalance": "2色の絶対値の平均（LeftRightImbalance）[0,1]",
    "axis": "両色の駒価値で重み付けした平均の筋（BalanceAxis）[1,9]。5が中央"
  },
  "副作用": [],
  "エラー": []
}
*/
struct BalanceReading {
    double black_imbalance{0.0};
    double white_imbalance{0.0};
    double imbalance{0.0};
    double axis{5.0};
};

/*
{
  "責務": {
    "measure_balance": "盤上の駒の左右の偏りと重心の筋を求める"
  },
  "処理": [
    "1: 玉を除く各駒の価値を色ごとに 1-4筋・6-9筋へ足す（5筋は重心にだけ数える）",
    "2: 色ごとの偏り、絶対値の平均、重心の筋を求める"
  ],
  "引数": {
    "position": "測る局面"
  },
  "戻り値": [
    "偏りの記録。対象の駒が無い項目は偏り0・重心5"
  ],
  "副作用": [],
  "エラー": []
}
*/
[[nodiscard]] BalanceReading measure_balance(const shogi::Position& position);

} // namespace kadoka::specialty::seesaw
