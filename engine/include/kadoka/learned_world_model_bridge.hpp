#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

namespace kadoka::shogi {

/*
{
  "責務": { "is_full_engine_legal_move": "学習モデル（潜在探索）が返した手を、Full Engine の実局面で検証する純粋関数（#221 の接続の口）" },
  "処理": [
    "generate_legal_moves(position) で Full Engine の合法手を生成する",
    "候補手の移動元・移動先・打ち駒・成りの4項目が一致する合法手があれば true を返す",
    "一致しなければ false を返す"
  ],
  "引数": {
    "position": "検証に使う実局面（Full Engine の盤面・持ち駒・手番）",
    "candidate": "学習モデル側の探索が選んだ手"
  },
  "戻り値": { "legal": "Full Engine の合法手に含まれれば true、含まれなければ false" },
  "副作用": { "なし": "局面と候補手を読むだけで、状態を変更しない" },
  "エラー": { "なし": "不正な候補手は例外ではなく false として返す" },
  "補足": [
    "潜在空間の値（latent）は扱わない。潜在表現の型は仕様不足のため未確定（#221）",
    "Full Engine 探索（Engine::search）への接続は #210 の Strategy 契約が決まるまで行わない",
    "千日手や打ち歩詰めなど、合法手生成で除外される手の扱いは generate_legal_moves の規則に従う"
  ]
}
*/
[[nodiscard]] bool is_full_engine_legal_move(const Position& position, const Move& candidate);

} // namespace kadoka::shogi
