#include "kadoka/minimax_regret/linear_solver.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::minimax_regret {

/* {
  "責務": "A | b",
  "処理": [
    "係数の最大絶対値から相対しきい値（最大絶対値 × 次元 × 機械イプシロン）を求める",
    "各列で絶対値最大の行を枢軸にする",
    "枢軸がしきい値以下なら特異として拒否する",
    "他の行から列を消す",
    "解の列を返す"
  ],
  "引数": {
    "augmented": "拡張行列（行ごとに係数と右辺）"
  },
  "戻り値": {
    "solution": "解の列"
  },
  "副作用": [
    "augmented を書き換える"
  ],
  "エラー": [
    "特異なら runtime_error"
  ],
  "補足": [
    "しきい値を行列の大きさに比例させ、特徴の尺度（例えば 1e-7 程度）によって特異と誤判定しないようにする（#374）"
  ]
} */
std::vector<double> solve_linear_system(std::vector<std::vector<double>>& augmented) {
    const std::size_t dim = augmented.size();
    // 係数部分（右辺を除く）の最大絶対値に比例したしきい値を使う。全部0なら、しきい値も0になり特異と判定される。
    double scale = 0.0;
    for (std::size_t row = 0; row < dim; ++row)
        for (std::size_t k = 0; k < dim; ++k)
            scale = std::max(scale, std::abs(augmented[row][k]));
    const double tolerance = scale * static_cast<double>(dim) * std::numeric_limits<double>::epsilon();

    for (std::size_t col = 0; col < dim; ++col) {
        // 絶対値が最大の行を枢軸にして、桁落ちを避ける。
        std::size_t pivot = col;
        for (std::size_t row = col + 1; row < dim; ++row)
            if (std::abs(augmented[row][col]) > std::abs(augmented[pivot][col]))
                pivot = row;
        // しきい値以下（NaN を含む）の枢軸は特異として拒否する。
        if (!(std::abs(augmented[pivot][col]) > tolerance))
            throw std::runtime_error("regret predictor normal equations are singular");
        std::swap(augmented[pivot], augmented[col]);

        // 枢軸の列を、他のすべての行から消す。
        for (std::size_t row = 0; row < dim; ++row) {
            if (row == col)
                continue;
            const double factor = augmented[row][col] / augmented[col][col];
            for (std::size_t k = col; k <= dim; ++k)
                augmented[row][k] -= factor * augmented[col][k];
        }
    }

    std::vector<double> solution(dim);
    for (std::size_t i = 0; i < dim; ++i)
        solution[i] = augmented[i][dim] / augmented[i][i];
    return solution;
}

} // namespace kadoka::minimax_regret
