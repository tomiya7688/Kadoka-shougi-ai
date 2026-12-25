#pragma once

/*
{
  "責務": { "tetris_dynamics": "既知の Tetris シミュレータを、想像ロールアウトの動力学の口（State, Action -> ModelTransition）に合わせて渡す" },
  "処理": [
    "盤面を複製し、apply_placement で1手進める（実シミュレータ）",
    "報酬は消した行数、継続確率は終局していなければ1、終局していれば0にする",
    "終局済みの盤面は吸収状態として、報酬0・継続0・盤面不変を返す"
  ],
  "補足": [
    "学習した世界モデルの代わりに、既知の simulator を動力学として使う比較の基準線（baseline）である",
    "報酬に評価式（EvaluationWeights）の加点は入れない。評価式は方策側の heuristic であり、環境の報酬ではないため",
    "終局を報酬の罰では表さず、継続確率 0 で表す。割引収益と λ-return が終端を正しく切るため"
  ]
}
*/

#include "kadoka/tetris/tetris_state.hpp"
#include "kadoka/world_model/imagination.hpp"

namespace kadoka::tetris {

/* 想像ロールアウトの1遷移の型（次の Tetris 盤面と ModelStep）。 */
using TetrisTransition = kadoka::world_model::ModelTransition<TetrisState>;

/*
{
  "責務": { "simulator_dynamics": "既知の Tetris シミュレータで1手進め、想像ロールアウトの1遷移として返す" },
  "処理": [
    "state が終局済みなら、盤面を変えず報酬0・継続確率0の遷移を返す",
    "そうでなければ state を複製し、apply_placement で placement を適用する",
    "報酬に消した行数、継続確率に終局していなければ1（終局なら0）を入れる"
  ],
  "引数": {
    "state": "現在の盤面。書き換えない",
    "placement": "置く手（回転と列）。終局済みの盤面では無視される"
  },
  "戻り値": { "transition": "次の盤面と、報酬・継続確率を持つ ModelTransition" },
  "副作用": ["なし。state は変更されない"],
  "エラー": { "std::invalid_argument": "終局していない盤面で placement が合法でない時（apply_placement の拒否をそのまま伝える）" }
}
*/
TetrisTransition simulator_dynamics(const TetrisState& state, const Placement& placement);

} /* namespace kadoka::tetris */
