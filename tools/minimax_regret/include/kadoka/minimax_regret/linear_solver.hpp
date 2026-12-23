#pragma once

/* {
  "責務": "拡張行列で与えた連立一次方程式を、部分枢軸付きガウスの消去法で解く共通部品を提供する。RegretPredictor（#374）と representation_probe（#289）の正規方程式で共用する",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <vector>

namespace kadoka::minimax_regret {

/* {
  "責務": {
    "solve_linear_system": "係数行列と右辺を並べた拡張行列から、連立一次方程式の解を求める"
  },
  "処理": [
    "係数の最大絶対値から相対しきい値（最大絶対値 × 次元 × 機械イプシロン）を求める",
    "各列で絶対値最大の行を枢軸にする",
    "枢軸がしきい値以下なら特異として拒否する",
    "他の行から列を消す",
    "解の列を返す"
  ],
  "引数": {
    "augmented": "拡張行列（行ごとに係数と右辺）。次元は行数で、各行は次元+1 の要素を持つ"
  },
  "戻り値": {
    "solution": "解の列"
  },
  "副作用": [
    "augmented を書き換える"
  ],
  "エラー": [
    "特異（NaN を含む場合を含む）なら runtime_error"
  ],
  "補足": [
    "しきい値を行列の大きさに比例させ、特徴の尺度（例えば 1e-7 程度）によって特異と誤判定しないようにする（#374）"
  ]
} */
std::vector<double> solve_linear_system(std::vector<std::vector<double>>& augmented);

} // namespace kadoka::minimax_regret
