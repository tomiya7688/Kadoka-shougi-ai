#pragma once

// {
//   責務: [捕獲連鎖の長さを、両陣営が交互に取る最長の列として数える（#325 の capture-chain 指標）],
//   依存: [kadoka_shogi_core（合法手の生成・局面遷移）]
// }

#include "kadoka/position.hpp"

namespace kadoka::population {

/* {
  "責務": "capture_chain_length: 手番側から始まる捕獲の最長の連鎖（両陣営が交互に取る列）の長さを返す",
  "処理": ["1: max_plies が1以上か確かめる", "2: 取る手を全て試し、取った後の局面の連鎖と合わせて最長を求める", "3: max_plies に達したら打ち切る"],
  "引数": {"position": "数える局面（変更しない）", "max_plies": "数える上限（手数、1以上。#325 仮の値で既定は4）"},
  "戻り値": "連鎖の長さ（取る手が無ければ0）",
  "副作用": "なし",
  "エラー": "max_plies が1未満なら std::invalid_argument"
} */
[[nodiscard]] int capture_chain_length(const shogi::Position& position, int max_plies);

} // namespace kadoka::population
