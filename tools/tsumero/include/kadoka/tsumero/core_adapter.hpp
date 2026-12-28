#pragma once

/*
{
  "責務": "必至・詰めろ探索の口（TacticalPort）を Core の局面・合法手・王手判定・入玉宣言の裁定に接続する",
  "依存": ["kadoka_shogi_core（Core は改変しない）", "kadoka_shogi_tsumero"],
  "補足": [
    "打ち歩詰めと自玉を王手にする手は Core の合法手生成が除く",
    "千日手は局面の履歴が要るため判定しない（履歴付き局面の接続は #217）"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/tsumero/mate_threat.hpp"
#include "kadoka/types.hpp"

namespace kadoka::tsumero {

/*
{
  "責務": "手番だけを相手に渡した想定の局面を作る（合法な着手ではない）",
  "引数": { "position": "手番側が王手されていない局面" },
  "戻り値": "盤面と持ち駒が同じで、手番が逆、手数が1多い局面",
  "エラー": "手番側が王手されている時は std::invalid_argument を投げる"
}
*/
shogi::Position virtual_pass(const shogi::Position& position);

/*
{
  "責務": "Core の局面と着手を使う TacticalPort を作る",
  "戻り値": "合法手・着手後の局面・想定手番の可否と局面・入玉宣言の可否を設定した口"
}
*/
TacticalPort<shogi::Position, shogi::Move> make_core_port();

} /* namespace kadoka::tsumero */
