#pragma once

// 着手と局面を、SSM の入力になる固定次元の実数列へ変換する。
// 依存: kadoka_shogi_core（Position・Move）

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::mamba {

// 着手の特徴の次元（動かした駒 15・取った駒 15・移動元と移動先の筋段 4・打つ成る手番 3・手数 1）
inline constexpr std::size_t kMoveTokenDim = 38;
// 局面の要約の次元（盤上の駒数 28・持ち駒数 14・手番 2）
inline constexpr std::size_t kBoardTokenDim = 44;
// 1手分の入力トークンの次元（着手の特徴と局面の要約の連結）
inline constexpr std::size_t kStepTokenDim = kMoveTokenDim + kBoardTokenDim;

/*
{
  "責務": { "encode_move_token": "局面 before で指された着手を、固定次元の着手の特徴にする" },
  "処理": [
    "動かした駒の種類を one-hot にする（打つ時は持ち駒の種類）",
    "取られた駒の種類を one-hot にする（取らない時は全て0）",
    "移動元の筋段を正規化する（打つ時は0）と、移動先の筋段を正規化する",
    "打つ・成る・手番（先手なら1）・手数（上限で正規化）を並べる"
  ],
  "引数": {
    "before": "着手の前の局面（合法手であること）",
    "move": "指し手"
  },
  "戻り値": { "token": "着手の特徴（大きさは kMoveTokenDim）" },
  "副作用": {},
  "エラー": { "invalid_argument": "移動元が空の升を指すなど、着手の情報が不正な時" },
  "補足": ["局面の要約は encode_board_token で別に作る"]
}
*/
std::vector<float> encode_move_token(const shogi::Position& before, const shogi::Move& move);

/*
{
  "責務": { "encode_board_token": "局面の盤上の駒数・持ち駒数・手番を、固定次元の要約にする" },
  "処理": [
    "先後と駒の種類ごとに盤上の数を数え、18 で割って正規化する",
    "先後と駒の種類ごとの持ち駒数を、18 で割って正規化する",
    "手番を one-hot にする"
  ],
  "引数": { "position": "要約する局面" },
  "戻り値": { "token": "局面の要約（大きさは kBoardTokenDim）" },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<float> encode_board_token(const shogi::Position& position);

} // namespace kadoka::mamba
