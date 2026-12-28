#pragma once

#include "kadoka/lyrical_slime/board_mobilenet.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::lyrical_slime {

// 入力特徴面の枚数。手番側の駒14・相手の駒14・手番側の持ち駒7・相手の持ち駒7・反復回数1（Issue #400）。
inline constexpr int kFeaturePlanes = 43;
// 着手の種類の数。(走り 8方向×8距離 + 桂 2) × 成り/不成 + 打ち 7（Issue #400）。
inline constexpr int kActionChannels = 139;

/*
{
  "責務": { "encode_planes": "局面と履歴から、手番側を手前にそろえた特徴面を作る" },
  "引数": {
    "position": "入力の局面",
    "history": "対局の局面列（空でもよい）。反復回数の面に使う"
  },
  "戻り値": "kFeaturePlanes × 81 の CHW 配列。後手番は盤を180度回すので、先後反転した局面は同じ配列になる"
}
*/
std::vector<float> encode_planes(const shogi::Position& position, std::span<const shogi::Position> history = {});

/*
{
  "責務": { "action_index": "着手を Policy の logit の添字（channel × 81 + 移動先）へ対応づける" },
  "引数": { "move": "合法手", "side": "着手する側" },
  "戻り値": "0 以上 kActionChannels × 81 未満の添字。合法手どうしは重ならない",
  "エラー": "駒の動きとして表せない着手は std::invalid_argument を投げる"
}
*/
std::size_t action_index(const shogi::Move& move, shogi::Color side);

/*
{
  "責務": { "engine_config": "規模の preset を Core 接続用の入力面数と着手の種類数にそろえた設定を作る" },
  "引数": { "scale": "規模" },
  "戻り値": "input_channels=43、policy_channels=139 の設定"
}
*/
BoardMobileNetConfig engine_config(LyricalScale scale);

} // namespace kadoka::lyrical_slime
