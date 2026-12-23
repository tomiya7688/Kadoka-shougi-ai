#include "kadoka/psro/pool_math.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::psro {

namespace {

// 分布の総和が1からこの値以上ずれたら不正とみなす。
constexpr double kDistributionTolerance = 1e-9;

/*
{
  "責務": {
    "validate_matrix": "得点行列が空でなく、矩形で、全要素が有限値であることを確かめる"
  },
  "引数": {
    "payoff": "検査する行列"
  },
  "戻り値": "なし",
  "エラー": {
    "invalid_argument": "行列が不正なとき"
  }
}
*/
void validate_matrix(const Matrix& payoff) {
    if (payoff.empty() || payoff.front().empty()) {
        throw std::invalid_argument("得点行列は空であってはなりません");
    }
    const std::size_t cols = payoff.front().size();
    for (const auto& row : payoff) {
        if (row.size() != cols) {
            throw std::invalid_argument("得点行列は矩形でなければなりません");
        }
        for (double value : row) {
            if (!std::isfinite(value)) {
                throw std::invalid_argument("得点は有限値でなければなりません");
            }
        }
    }
}

/*
{
  "責務": {
    "validate_distribution": "混合戦略が指定の長さ・非負・総和1であることを確かめる"
  },
  "引数": {
    "dist": "検査する混合戦略",
    "size": "期待する長さ",
    "name": "エラー文に表示する名前"
  },
  "戻り値": "なし",
  "エラー": {
    "invalid_argument": "長さ、値、総和のいずれかが不正なとき"
  }
}
*/
void validate_distribution(std::span<const double> dist, std::size_t size, const char* name) {
    if (dist.size() != size) {
        throw std::invalid_argument(std::string(name) + " の長さが得点行列と一致しません");
    }
    double sum = 0.0;
    for (double value : dist) {
        if (!std::isfinite(value) || value < 0.0) {
            throw std::invalid_argument(std::string(name) + " は非負の有限値でなければなりません");
        }
        sum += value;
    }
    if (std::abs(sum - 1.0) > kDistributionTolerance) {
        throw std::invalid_argument(std::string(name) + " の総和は1でなければなりません");
    }
}

/*
{
  "責務": {
    "validate_finite_nonnegative": "非負の有限値（許容差など）であることを確かめる"
  },
  "引数": {
    "value": "検査する値",
    "name": "エラー文に表示する名前"
  },
  "戻り値": "なし",
  "エラー": {
    "invalid_argument": "値が有限でない、または負のとき"
  }
}
*/
void validate_finite_nonnegative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は0以上の有限値でなければなりません");
    }
}

/*
{
  "責務": {
    "matrix_times_vector": "行列 A と列ベクトル q の積 A q を計算する"
  },
  "引数": {
    "payoff": "得点行列",
    "col": "列側の混合戦略"
  },
  "戻り値": "各行の期待得点 (A q)_i の一覧"
}
*/
std::vector<double> matrix_times_vector(const Matrix& payoff, std::span<const double> col) {
    std::vector<double> result(payoff.size(), 0.0);
    for (std::size_t i = 0; i < payoff.size(); ++i) {
        double sum = 0.0;
        for (std::size_t j = 0; j < col.size(); ++j) {
            sum += payoff[i][j] * col[j];
        }
        result[i] = sum;
    }
    return result;
}

/*
{
  "責務": {
    "vector_times_matrix": "行の混合戦略 p と行列 A の積 p^T A を計算する"
  },
  "引数": {
    "payoff": "得点行列",
    "row": "行側の混合戦略"
  },
  "戻り値": "各列の期待得点 (p^T A)_j の一覧"
}
*/
std::vector<double> vector_times_matrix(const Matrix& payoff, std::span<const double> row) {
    std::vector<double> result(payoff.front().size(), 0.0);
    for (std::size_t i = 0; i < payoff.size(); ++i) {
        for (std::size_t j = 0; j < result.size(); ++j) {
            result[j] += row[i] * payoff[i][j];
        }
    }
    return result;
}

/*
{
  "責務": {
    "normalize_positive": "非負の後悔値を総和1の戦略へ変換する。全て0なら一様分布にする"
  },
  "引数": {
    "regret": "後悔値の一覧"
  },
  "戻り値": "混合戦略"
}
*/
std::vector<double> normalize_positive(const std::vector<double>& regret) {
    double sum = 0.0;
    for (double value : regret) {
        sum += std::max(value, 0.0);
    }
    std::vector<double> strategy(regret.size(), 1.0 / static_cast<double>(regret.size()));
    if (sum > 0.0) {
        for (std::size_t k = 0; k < regret.size(); ++k) {
            strategy[k] = std::max(regret[k], 0.0) / sum;
        }
    }
    return strategy;
}

} // namespace

NashApproximation solve_zero_sum(const Matrix& payoff, std::size_t iterations) {
    validate_matrix(payoff);
    if (iterations == 0) {
        throw std::invalid_argument("反復回数は1以上でなければなりません");
    }
    const std::size_t rows = payoff.size();
    const std::size_t cols = payoff.front().size();

    std::vector<double> row_regret(rows, 0.0);
    std::vector<double> col_regret(cols, 0.0);
    std::vector<double> row_sum(rows, 0.0);
    std::vector<double> col_sum(cols, 0.0);

    for (std::size_t t = 0; t < iterations; ++t) {
        const std::vector<double> p = normalize_positive(row_regret);
        const std::vector<double> q = normalize_positive(col_regret);
        for (std::size_t i = 0; i < rows; ++i) {
            row_sum[i] += p[i];
        }
        for (std::size_t j = 0; j < cols; ++j) {
            col_sum[j] += q[j];
        }

        // 行側は得点を最大化し、列側は得点を最小化する。
        const std::vector<double> aq = matrix_times_vector(payoff, q);
        const std::vector<double> pa = vector_times_matrix(payoff, p);
        double value = 0.0;
        for (std::size_t i = 0; i < rows; ++i) {
            value += p[i] * aq[i];
        }
        for (std::size_t i = 0; i < rows; ++i) {
            row_regret[i] = std::max(0.0, row_regret[i] + aq[i] - value);
        }
        for (std::size_t j = 0; j < cols; ++j) {
            col_regret[j] = std::max(0.0, col_regret[j] + value - pa[j]);
        }
    }

    NashApproximation result;
    const double inverse = 1.0 / static_cast<double>(iterations);
    result.row.resize(rows);
    result.col.resize(cols);
    for (std::size_t i = 0; i < rows; ++i) {
        result.row[i] = row_sum[i] * inverse;
    }
    for (std::size_t j = 0; j < cols; ++j) {
        result.col[j] = col_sum[j] * inverse;
    }
    result.value = 0.0;
    const std::vector<double> aq = matrix_times_vector(payoff, result.col);
    for (std::size_t i = 0; i < rows; ++i) {
        result.value += result.row[i] * aq[i];
    }
    result.exploitability = exploitability(payoff, result.row, result.col);
    result.iterations = iterations;
    return result;
}

double exploitability(const Matrix& payoff, std::span<const double> row, std::span<const double> col) {
    validate_matrix(payoff);
    validate_distribution(row, payoff.size(), "行側の混合戦略");
    validate_distribution(col, payoff.front().size(), "列側の混合戦略");
    const std::vector<double> aq = matrix_times_vector(payoff, col);
    const std::vector<double> pa = vector_times_matrix(payoff, row);
    double value = 0.0;
    for (std::size_t i = 0; i < row.size(); ++i) {
        value += row[i] * aq[i];
    }
    const double row_best = *std::max_element(aq.begin(), aq.end());
    const double col_best = *std::min_element(pa.begin(), pa.end());
    return std::max(0.0, (row_best - value) + (value - col_best));
}

double best_response_value(const Matrix& payoff, std::span<const double> col) {
    validate_matrix(payoff);
    validate_distribution(col, payoff.front().size(), "列側の混合戦略");
    const std::vector<double> aq = matrix_times_vector(payoff, col);
    return *std::max_element(aq.begin(), aq.end());
}

bool accepts_candidate(std::span<const double> candidate_vs_opponents, std::span<const double> opponent_mix,
                       double current_value, double min_gain) {
    validate_distribution(opponent_mix, candidate_vs_opponents.size(), "相手の混合戦略");
    for (double value : candidate_vs_opponents) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("候補の得点は有限値でなければなりません");
        }
    }
    if (!std::isfinite(current_value)) {
        throw std::invalid_argument("現在の期待得点は有限値でなければなりません");
    }
    validate_finite_nonnegative(min_gain, "最小利得");
    double expected = 0.0;
    for (std::size_t j = 0; j < candidate_vs_opponents.size(); ++j) {
        expected += candidate_vs_opponents[j] * opponent_mix[j];
    }
    return expected - current_value > min_gain;
}

bool is_duplicate_member(std::span<const double> a, std::span<const double> b, double tolerance) {
    if (a.size() != b.size()) {
        throw std::invalid_argument("比較する得点ベクトルの長さが一致しません");
    }
    validate_finite_nonnegative(tolerance, "許容差");
    double max_diff = 0.0;
    for (std::size_t k = 0; k < a.size(); ++k) {
        max_diff = std::max(max_diff, std::abs(a[k] - b[k]));
    }
    return max_diff <= tolerance;
}

bool can_add_to_pool(const Matrix& existing_rows, std::span<const double> candidate_vs_opponents,
                     std::span<const double> opponent_mix, double current_value, double min_gain, double tolerance) {
    if (!accepts_candidate(candidate_vs_opponents, opponent_mix, current_value, min_gain)) {
        return false;
    }
    for (const auto& row : existing_rows) {
        if (is_duplicate_member(row, candidate_vs_opponents, tolerance)) {
            return false;
        }
    }
    return true;
}

} // namespace kadoka::psro
