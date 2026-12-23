#include "kadoka/league/nash_averaging.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::league {
namespace {

/* 勝率と利得の対称性・範囲の許容誤差（入力の表記誤差を吸収する値。#239） */
constexpr double kSymmetryTolerance = 1e-9;

/* 単体法の枢軸判定の許容誤差（#239） */
constexpr double kPivotEpsilon = 1e-12;

/* 単体法の最大枢軸回数（Bland 則は有限回で止まるが、暴走を防ぐ上限。#239） */
constexpr std::size_t kMaxPivots = 1000000;

/* 値が有限で、与えた範囲内にあるかを検査する */
/* {
  "責務": "is_in_range: 値が有限かつ [low, high] の範囲内か検査する",
  "引数": {"value": "検査する値", "low": "下限", "high": "上限"},
  "戻り値": "範囲内なら true"
} */
bool is_in_range(double value, double low, double high) {
    return std::isfinite(value) && value >= low && value <= high;
}

/* 正方かつ反対称な利得行列であることを検査する */
/* {
  "責務": "validate_antisymmetric_payoff: 利得行列が正方・反対称・|値| <= 0.5 であることを検査する",
  "引数": {"payoff": "検査する n×n 行列"},
  "エラー": "条件に違反すれば std::invalid_argument"
} */
void validate_antisymmetric_payoff(const std::vector<std::vector<double>>& payoff) {
    const std::size_t n = payoff.size();
    if (n == 0)
        throw std::invalid_argument("利得行列が空です");
    for (const auto& row : payoff) {
        if (row.size() != n)
            throw std::invalid_argument("利得行列が正方ではありません");
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            if (!is_in_range(payoff[i][j], -0.5 - kSymmetryTolerance, 0.5 + kSymmetryTolerance))
                throw std::invalid_argument("利得の値が [-0.5, 0.5] の範囲外です");
            if (std::abs(payoff[i][j] + payoff[j][i]) > kSymmetryTolerance)
                throw std::invalid_argument("利得行列が反対称ではありません");
        }
    }
}

/* 単体法の表を1回枢軸操作する */
/* {
  "責務": "pivot: 表の (row, column) を枢軸として掃き出し、目的関数行も更新する",
  "引数": {
    "tableau": "制約の表（変更される）",
    "objective": "既約費用の行（変更される）",
    "basis": "各行の基底変数（変更される）",
    "row": "離脱する行",
    "column": "入る列"
  },
  "副作用": "表・目的関数行・基底が更新される"
} */
void pivot(std::vector<std::vector<double>>& tableau, std::vector<double>& objective, std::vector<std::size_t>& basis,
           std::size_t row, std::size_t column) {
    const double pivot_value = tableau[row][column];
    for (double& value : tableau[row])
        value /= pivot_value;
    for (std::size_t i = 0; i < tableau.size(); ++i) {
        if (i == row)
            continue;
        const double factor = tableau[i][column];
        if (factor == 0.0)
            continue;
        for (std::size_t c = 0; c < tableau[i].size(); ++c)
            tableau[i][c] -= factor * tableau[row][c];
    }
    const double objective_factor = objective[column];
    for (std::size_t c = 0; c < objective.size(); ++c)
        objective[c] -= objective_factor * tableau[row][c];
    basis[row] = column;
}

} // namespace

std::vector<double> solve_nash_weights(const std::vector<std::vector<double>>& payoff) {
    validate_antisymmetric_payoff(payoff);
    const std::size_t n = payoff.size();
    /* 列は y（n個）、スラック（n個）、右辺の順。B = payoff + 1 は正なので原点は実行可能 */
    const std::size_t rhs = 2 * n;
    std::vector<std::vector<double>> tableau(n, std::vector<double>(2 * n + 1, 0.0));
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j)
            tableau[i][j] = payoff[i][j] + 1.0;
        tableau[i][n + i] = 1.0;
        tableau[i][rhs] = 1.0;
    }
    /* 最大化する目的 Σy の既約費用（最大化なので y の列は -1） */
    std::vector<double> objective(2 * n + 1, 0.0);
    for (std::size_t j = 0; j < n; ++j)
        objective[j] = -1.0;
    std::vector<std::size_t> basis(n);
    for (std::size_t i = 0; i < n; ++i)
        basis[i] = n + i;

    for (std::size_t iteration = 0;; ++iteration) {
        if (iteration >= kMaxPivots)
            throw std::runtime_error("Nash 均衡の単体法が上限回数で収束しませんでした");
        /* Bland 則: 負の既約費用をもつ最小添字の列を入れる（循環を防ぐ） */
        std::size_t entering = rhs;
        for (std::size_t c = 0; c < rhs; ++c) {
            if (objective[c] < -kPivotEpsilon) {
                entering = c;
                break;
            }
        }
        if (entering == rhs)
            break;
        /* 最小比率の行を離脱させる。同率なら基底添字の小さい行を選ぶ */
        std::size_t leaving = n;
        double best_ratio = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < n; ++i) {
            if (tableau[i][entering] <= kPivotEpsilon)
                continue;
            const double ratio = tableau[i][rhs] / tableau[i][entering];
            const bool better = ratio < best_ratio - kPivotEpsilon;
            const bool tie = std::abs(ratio - best_ratio) <= kPivotEpsilon;
            if (leaving == n || better || (tie && basis[i] < basis[leaving])) {
                leaving = i;
                best_ratio = ratio;
            }
        }
        if (leaving == n)
            throw std::runtime_error("Nash 均衡の LP が非有界になりました（入力を確認してください）");
        pivot(tableau, objective, basis, leaving, entering);
    }

    std::vector<double> y(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        if (basis[i] < n)
            y[basis[i]] = std::max(0.0, tableau[i][rhs]);
    }
    double total = 0.0;
    for (const double value : y)
        total += value;
    if (total <= kPivotEpsilon)
        throw std::runtime_error("Nash 均衡の正規化に失敗しました");
    /* 対称ゼロ和ゲームの値は 0 なので、1 / Σy - 1 は 0 に近いはず。大きくずれたら数値的な失敗（許容 1e-7 は #239） */
    if (std::abs(1.0 / total - 1.0) > 1e-7)
        throw std::runtime_error("Nash 均衡の値が 0 から大きくずれました");
    for (double& value : y)
        value /= total;
    return y;
}

double subgame_value_against_all(const std::vector<std::vector<double>>& payoff,
                                 const std::vector<std::size_t>& subset) {
    validate_antisymmetric_payoff(payoff);
    const std::size_t n = payoff.size();
    if (subset.empty())
        throw std::invalid_argument("部分集合が空です");
    std::vector<std::size_t> sorted = subset;
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t t = 0; t < sorted.size(); ++t) {
        if (sorted[t] >= n || (t > 0 && sorted[t] == sorted[t - 1]))
            throw std::invalid_argument("部分集合の添字が範囲外か重複しています");
    }
    /* 部分集合の反対称な部分行列で Nash 混合戦略を求める */
    std::vector<std::vector<double>> sub(sorted.size(), std::vector<double>(sorted.size(), 0.0));
    for (std::size_t a = 0; a < sorted.size(); ++a) {
        for (std::size_t b = 0; b < sorted.size(); ++b)
            sub[a][b] = payoff[sorted[a]][sorted[b]];
    }
    const std::vector<double> weight = solve_nash_weights(sub);
    /* 全個体 k が部分集合の混合戦略に対して受ける得点の最大値 */
    double best = -std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < n; ++k) {
        double score = 0.0;
        for (std::size_t t = 0; t < sorted.size(); ++t)
            score += weight[t] * payoff[k][sorted[t]];
        best = std::max(best, score);
    }
    return best;
}

NashAveragingResult evaluate_nash_averaging(const std::vector<double>& individual_rating,
                                            const std::vector<std::vector<double>>& win_rate) {
    const std::size_t n = individual_rating.size();
    if (n < 2)
        throw std::invalid_argument("Nash averaging には2個体以上が必要です");
    if (win_rate.size() != n)
        throw std::invalid_argument("勝率行列と rating の個体数が一致しません");
    for (std::size_t i = 0; i < n; ++i) {
        if (win_rate[i].size() != n)
            throw std::invalid_argument("勝率行列が正方ではありません");
        if (!std::isfinite(individual_rating[i]))
            throw std::invalid_argument("rating が有限ではありません");
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            if (!is_in_range(win_rate[i][j], 0.0, 1.0))
                throw std::invalid_argument("勝率が [0, 1] の範囲外です");
        }
        if (std::abs(win_rate[i][i] - 0.5) > kSymmetryTolerance)
            throw std::invalid_argument("自己対局の勝率は 0.5 である必要があります");
    }
    /* 中心化済みの利得 A[i][j] = (勝率_ij - 勝率_ji) / 2 は反対称になり、勝率_ij - 0.5 と一致する */
    std::vector<std::vector<double>> payoff(n, std::vector<double>(n, 0.0));
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            if (std::abs(win_rate[i][j] + win_rate[j][i] - 1.0) > kSymmetryTolerance)
                throw std::invalid_argument("勝率が対称条件（勝率_ij + 勝率_ji = 1）を満たしません");
            payoff[i][j] = (win_rate[i][j] - win_rate[j][i]) / 2.0;
        }
    }

    NashAveragingResult result;
    result.individual_rating = individual_rating;
    result.matchup_vector = payoff;
    result.nash_weight = solve_nash_weights(payoff);

    std::vector<std::size_t> all(n);
    for (std::size_t i = 0; i < n; ++i)
        all[i] = i;
    const double full_value = subgame_value_against_all(payoff, all);
    result.population_contribution.assign(n, 0.0);
    for (std::size_t removed = 0; removed < n; ++removed) {
        std::vector<std::size_t> rest;
        rest.reserve(n - 1);
        for (std::size_t i = 0; i < n; ++i) {
            if (i != removed)
                rest.push_back(i);
        }
        result.population_contribution[removed] = subgame_value_against_all(payoff, rest) - full_value;
    }
    return result;
}

} // namespace kadoka::league
