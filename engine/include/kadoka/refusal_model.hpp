#pragma once

#include <cstdint>

namespace kadoka::shogi {

// 千日手を拒否するために相手が払う代償の成分。すべて 0 以上の有限な値とする。
/*
{
  "責務": { "RefusalComponents": "千日手を拒否する代償の成分を保持する" },
  "フィールド": {
    "eval_loss": "評価値の損失（呼び出し側が正規化した値）",
    "king_safety_loss": "玉の安全度の損失",
    "pawn_weakness": "歩の弱体化",
    "material_concession": "駒の譲歩",
    "time_cost": "消費した時間",
    "complexity": "局面の複雑さの増加"
  },
  "補足": ["各成分の単位は呼び出し側が揃える（#356 の本文に単位の定義が無い）"]
}
*/
struct RefusalComponents {
    double eval_loss{0.0};
    double king_safety_loss{0.0};
    double pawn_weakness{0.0};
    double material_concession{0.0};
    double time_cost{0.0};
    double complexity{0.0};
};

// 成分ごとの重み。すべて 0 以上の有限な値とする。
/*
{
  "責務": { "RefusalWeights": "代償の各成分に掛ける重みを保持する" },
  "フィールド": {
    "eval_loss": "評価値の損失の重み",
    "king_safety_loss": "玉の安全度の損失の重み",
    "pawn_weakness": "歩の弱体化の重み",
    "material_concession": "駒の譲歩の重み",
    "time_cost": "消費時間の重み",
    "complexity": "複雑さの増加の重み"
  },
  "補足": ["既定値はすべて 1.0。#356 の未確定値で、実測後に設定化して決める"]
}
*/
struct RefusalWeights {
    double eval_loss{1.0};           // #356 の未確定値（既定の重み 1.0）
    double king_safety_loss{1.0};    // #356 の未確定値（既定の重み 1.0）
    double pawn_weakness{1.0};       // #356 の未確定値（既定の重み 1.0）
    double material_concession{1.0}; // #356 の未確定値（既定の重み 1.0）
    double time_cost{1.0};           // #356 の未確定値（既定の重み 1.0）
    double complexity{1.0};          // #356 の未確定値（既定の重み 1.0）
};

// 千日手を拒否する代償（RefusalCost）を、成分の重み付き和として計算する。
/*
{
  "責務": { "refusal_cost": "千日手を拒否する代償を重み付き和で計算する" },
  "処理": [
    "各成分と重みが 0 以上の有限な値であることを検査する",
    "成分と重みの積の総和を返す"
  ],
  "引数": {
    "components": "代償の成分",
    "weights": "成分ごとの重み（省略時は既定の重み）"
  },
  "戻り値": { "cost": "代償の値。0 以上" },
  "エラー": { "std::invalid_argument": "成分または重みが負、または非有限のとき" },
  "補足": ["相手の評価の変化を組み込むのは探索の後の作業（依存: 探索）"]
}
*/
[[nodiscard]] double refusal_cost(const RefusalComponents& components, const RefusalWeights& weights = {});

} // namespace kadoka::shogi
