#pragma once

/*
{
  "責務": { "tetris_rollout": "盤面の特徴量（高さ・穴・凹凸）と評価式を作り、実際の Tetris 本体で動かす real rollout の実行回数（費用）を数える" },
  "処理": [
    "盤面から列の高さ、穴の数、凹凸の和を計算する",
    "特徴量を重みで和にして局面の評価値にする",
    "各手を実際のシミュレータで試し、評価値が最も高い手を選んで進める",
    "シミュレータを呼んだ回数を real_steps として数える"
  ],
  "補足": [
    "想像ロールアウト（World Model による進行）は未実装（依存: #221 の dynamics、#211 の共通 Trainer）",
    "評価の重みは既定値。学習による置き換えは未実装（依存: #211）"
  ]
}
*/

#include "kadoka/tetris/tetris_state.hpp"

#include <cstddef>
#include <cstdint>

namespace kadoka::tetris {

/*
{
  "責務": { "BoardFeatures": "盤面の特徴量を保持する" },
  "フィールド": {
    "aggregate_height": "各列の高さ（一番上の埋まったマスの行 + 1）の合計",
    "max_height": "最も高い列の高さ",
    "holes": "各列で、一番上の埋まったマスより下にある空マスの合計",
    "bumpiness": "隣り合う列の高さの差の絶対値の合計"
  }
}
*/
struct BoardFeatures {
    int aggregate_height = 0;
    int max_height = 0;
    int holes = 0;
    int bumpiness = 0;
};

/*
{
  "責務": { "EvaluationWeights": "局面の評価式の重みを保持する。値は既定値で、学習により置き換える対象" },
  "フィールド": {
    "lines": "1手で消した行の1行あたりの加点",
    "aggregate_height": "合計高さ1あたりの加点。負なら高さを罰する",
    "holes": "穴1個あたりの加点。負なら穴を罰する",
    "bumpiness": "凹凸1あたりの加点。負なら凹凸を罰する"
  },
  "補足": ["既定値は、穴を最も重く、次に高さ、凹凸を最も軽く罰する順序だけを根拠にして決めた。値の大きさの根拠は実験で確かめていない"]
}
*/
struct EvaluationWeights {
    double lines = 1.0;
    double aggregate_height = -0.5;
    double holes = -1.0;
    double bumpiness = -0.2;
};

/*
{
  "責務": { "RolloutResult": "real rollout の結果と費用（シミュレータを呼んだ回数）を保持する" },
  "フィールド": {
    "total_lines": "rollout 中に消した行の合計",
    "steps": "実際に置いた手の数",
    "real_steps": "シミュレータ（apply_placement）を呼んだ回数。候補の試行も含む",
    "game_over": "rollout の終了時点で終局していたか",
    "final_state": "rollout の終了時点の盤面"
  }
}
*/
struct RolloutResult {
    std::uint64_t total_lines = 0;
    std::size_t steps = 0;
    std::size_t real_steps = 0;
    bool game_over = false;
    TetrisState final_state;
};

/*
{
  "責務": { "extract_features": "盤面から列の高さ、穴、凹凸を数える" },
  "引数": { "state": "特徴量を数える盤面" },
  "戻り値": { "features": "数えた特徴量" },
  "補足": ["queue の内容は特徴量に含めない。先読み列の使い方は評価式を作る側が決める"]
}
*/
BoardFeatures extract_features(const TetrisState& state);

/*
{
  "責務": { "evaluate_board": "特徴量と重みから局面の評価値を求める" },
  "引数": {
    "features": "局面の特徴量",
    "weights": "評価式の重み"
  },
  "戻り値": { "score": "評価値。大きいほど良い" }
}
*/
double evaluate_board(const BoardFeatures& features, const EvaluationWeights& weights);

/*
{
  "責務": { "run_real_rollout": "各手を実際のシミュレータで試し、評価値が最も高い手を選ぶことを depth 回まで繰り返す" },
  "処理": [
    "終局していなければ、合法手を列挙する",
    "各手を複製した盤面へ適用し、消した行の加点と評価値を比べる",
    "評価値が同じ場合は列挙順が先の手を選ぶ",
    "選んだ手の結果を採用し、消した行を加える",
    "合法手が無い、または depth に達したら止める"
  ],
  "引数": {
    "start": "開始盤面。書き換えない",
    "depth": "置く手数の上限",
    "weights": "評価式の重み"
  },
  "戻り値": { "result": "結果と費用" },
  "副作用": ["なし。start は変更されない"],
  "エラー": { "std::invalid_argument": "apply_placement が拒否した場合（通常は起きない）" }
}
*/
RolloutResult run_real_rollout(const TetrisState& start, std::size_t depth, const EvaluationWeights& weights);

} /* namespace kadoka::tetris */
