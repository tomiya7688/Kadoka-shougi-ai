#pragma once

#include <cstddef>
#include <vector>

namespace kadoka::opponent {

/*
{
  "責務": { "MatrixPolicyChoice": "利得表から求めた robust 手（maxmin）と搾取手（事後期待値最大）の番号と評価値を保持する" },
  "フィールド": {
    "robust_action": "相手の最悪のカテゴリでも利得が最大になる自分の行動番号",
    "exploit_action": "相手の推定分布の下で期待利得が最大になる自分の行動番号",
    "robust_value": "robust 手の最悪利得（maxmin の値）",
    "exploit_value": "搾取手の期待利得"
  },
  "処理": ["行動番号と評価値をそのまま保持する"]
}
*/
struct MatrixPolicyChoice {
    std::size_t robust_action = 0;
    std::size_t exploit_action = 0;
    double robust_value = 0.0;
    double exploit_value = 0.0;
};

/*
{
  "責務": { "choose_matrix_policy": "自分の行動と相手の行動カテゴリの利得表から、robust 手と搾取手を純粋関数として求める。手の生成や対局は行わない" },
  "処理": [
    "利得表の形（行数1以上、各行の列数がカテゴリ数と一致）と有限性を検証する",
    "推定分布の長さ、各値の非負・有限、合計が1（許容誤差 1e-9）であることを検証する",
    "各行動について最悪利得 min_c U[a][c] を求め、最大の行動を robust 手とする（同値は小さい番号）",
    "各行動について期待利得 sum_c p[c] * U[a][c] を求め、最大の行動を搾取手とする（同値は小さい番号）"
  ],
  "引数": {
    "payoff": "payoff[a][c] は自分の行動 a を相手のカテゴリ c に対して行った時の自分の利得",
    "opponent_distribution": "相手のカテゴリの推定確率（OpponentModel::posterior の結果を想定）"
  },
  "戻り値": { "MatrixPolicyChoice": "robust 手と搾取手の番号と評価値" },
  "エラー": { "std::invalid_argument": "利得表が空、行の長さ不一致、非有限値、分布の長さ・値・合計が不正" }
}
*/
MatrixPolicyChoice choose_matrix_policy(const std::vector<std::vector<double>>& payoff,
                                        const std::vector<double>& opponent_distribution);

} /* namespace kadoka::opponent */
