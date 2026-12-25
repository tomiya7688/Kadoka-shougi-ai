#pragma once

// 探索の評価値から、探索改善教師の Policy 分布を作る純粋関数を提供する。
// 依存: 標準ライブラリのみ（探索結果そのものには依存しない。自己対局と探索改善教師の接続は後続単位）

#include <span>
#include <vector>

namespace kadoka::mamba {

/*
{
  "責務": { "make_policy_target": "候補手ごとの探索評価値（センチポーン）を温度付き softmax で割り、教師の Policy 分布にする" },
  "処理": [
    "評価値と温度が有限で、温度が正であることを検査する",
    "評価値を温度で割り、最大値を引いてから指数を取る（オーバーフローを避ける）",
    "総和で割って確率にする"
  ],
  "引数": {
    "scores_cp": "候補手ごとの探索評価値（手番側から見たセンチポーン。生成順に並べる）",
    "temperature_cp": "softmax の温度（センチポーン単位。値は呼び出し側が与える。仮の値 #550）"
  },
  "戻り値": { "target": "候補手ごとの教師の確率（大きさは scores_cp と同じで、総和は 1）" },
  "副作用": {},
  "エラー": {
    "invalid_argument": "評価値が空、評価値が NaN・無限大を含む、または温度が有限でないか正でない時"
  },
  "補足": [
    "教師の分布は探索の評価から作るもので、外部棋譜の着手を絶対の正解にしない（#550）",
    "温度を小さくすると最大の評価の手に集中し、大きくすると一様に近づく"
  ]
}
*/
std::vector<double> make_policy_target(std::span<const double> scores_cp, double temperature_cp);

} // namespace kadoka::mamba
