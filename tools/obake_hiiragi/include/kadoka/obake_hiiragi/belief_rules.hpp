#pragma once

// 責務: おばけのヒイラギが信じている（誤った）駒の移動規則から、候補手だけを作る
// 依存: kadoka_shogi_core（局面・駒種・指し手の型のみ。合法手の一覧は使わない）

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <vector>

namespace kadoka::obake_hiiragi {

/*
{
  "責務": { "MoveStep": "駒の移動方向を1つ表す（左右・前後の成分と滑走の有無）" },
  "フィールド": {
    "file_delta": "筋方向の差分（-1・0・+1。桂馬は +1 か -1）",
    "forward_delta": "前進方向の差分（+1 は前、0 は横、-1 は後、桂馬は +2）。先手は段が減る向きが前",
    "slide": "true なら同じ方向へ空いている限り連続して進める"
  },
  "補足": ["向きは先後で反転するが、表は先手視点の前進で持つ"]
}
*/
struct MoveStep {
    int file_delta = 0;
    int forward_delta = 0;
    bool slide = false;
};

/*
{
  "責務": { "belief_steps": "おばけのヒイラギが信じている駒種ごとの移動方向集合を返す" },
  "処理": [
    "桂馬は除外（空の集合）",
    "飛車は縦横1マス、角は斜め1マス、香車は前1マス（本人の誤認識）",
    "金と銀は後方成分を除外する",
    "その他の駒（歩・玉・成駒・馬・龍）は通常の移動方向を使う（初期案。成駒は #470 で承認待ち）"
  ],
  "引数": { "type": "駒種" },
  "戻り値": { "steps": "その駒種の本人の移動方向。除外する駒は空" },
  "補足": ["合法手の一覧から規則を逆算しない。この表は固定の規則表である"]
}
*/
[[nodiscard]] std::vector<MoveStep> belief_steps(shogi::PieceType type);

/*
{
  "責務": { "normal_steps": "駒種の通常の移動方向集合を返す（信じている規則の対照。候補生成の補助にだけ使う）" },
  "処理": ["駒種ごとの固定表を返す", "成駒は金と同じ方向集合、馬と龍は斜め・縦横を組み合わせる"],
  "引数": { "type": "駒種" },
  "戻り値": { "steps": "通常の移動方向。玉は8方向、桂馬は2方向の跳び" },
  "補足": ["Core の合法手一覧は参照しない"]
}
*/
[[nodiscard]] std::vector<MoveStep> normal_steps(shogi::PieceType type);

/*
{
  "責務": { "generate_belief_candidates": "手番側の駒を本人の移動規則で動かした候補手を生成する（合法性は保証しない）" },
  "処理": [
    "盤上の手番側の駒を筋・段の順に走査する",
    "belief_steps の方向へ1マスまたは空いている限り進み、味方の駒の上では止まる",
    "成りの候補は、成れる駒が敵陣に関わる時に成りと不成の両方を作る（Core が拒否する）",
    "持ち駒は桂馬を除き、空いている全マスへの打ちを作る"
  ],
  "引数": { "position": "候補を作る局面（変更しない）" },
  "戻り値": { "moves": "本人の規則に基づく候補手の一覧。空の可能性がある" },
  "補足": [
    "候補の正しさはCoreが判定する。ここでは真の合法性を確かめない",
    "打ちの規則と成りの規則は未確定のため暫定（#470）"
  ]
}
*/
[[nodiscard]] std::vector<shogi::Move> generate_belief_candidates(const shogi::Position& position);

} // namespace kadoka::obake_hiiragi
