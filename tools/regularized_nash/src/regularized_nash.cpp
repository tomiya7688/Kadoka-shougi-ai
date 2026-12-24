#include "kadoka/regularized_nash/regularized_nash.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::regularized_nash {

namespace {

/* 方策の確率の合計が1からずれてよい最大量 */
constexpr double kSumTolerance = 1e-9;

/* {
  "責務": "値が有限であることを確かめる",
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す名前"
  },
  "戻り値": "なし（有限でなければ例外）",
  "副作用": "なし",
  "エラー": "有限でなければ std::invalid_argument を投げる"
} */
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限な値でなければなりません");
    }
}

/* {
  "責務": "方策が長さと確率分布の条件を満たすかを検査する",
  "引数": {
    "policy": "検査する方策",
    "size": "期待する要素数",
    "name": "エラー文に出す名前"
  },
  "戻り値": "なし（条件を満たさなければ例外）",
  "副作用": "なし",
  "エラー": "要素数の不一致、負または有限でない要素、合計が1からずれる場合に std::invalid_argument を投げる"
} */
void require_policy(const Policy& policy, std::size_t size, const char* name) {
    if (policy.size() != size) {
        throw std::invalid_argument(std::string(name) + " の要素数が一致しません");
    }
    double sum = 0.0;
    for (double probability : policy) {
        require_finite(probability, name);
        if (probability < 0.0) {
            throw std::invalid_argument(std::string(name) + " に負の確率があります");
        }
        sum += probability;
    }
    if (std::fabs(sum - 1.0) > kSumTolerance) {
        throw std::invalid_argument(std::string(name) + " の合計が1ではありません");
    }
}

/* {
  "責務": "参照方策を検査し、合計で割って確率分布にする。全要素が正であることを要求する",
  "引数": {
    "reference": "参照方策（要素数は size）",
    "size": "期待する要素数",
    "name": "エラー文に出す名前"
  },
  "戻り値": "合計が1の方策",
  "副作用": "なし",
  "エラー": "要素数の不一致、0以下または有限でない要素があれば std::invalid_argument を投げる"
} */
Policy normalized_reference(const Policy& reference, std::size_t size, const char* name) {
    if (reference.size() != size) {
        throw std::invalid_argument(std::string(name) + " の要素数が一致しません");
    }
    double sum = 0.0;
    for (double weight : reference) {
        require_finite(weight, name);
        if (weight <= 0.0) {
            throw std::invalid_argument(std::string(name) + " は全要素が正でなければなりません");
        }
        sum += weight;
    }
    Policy normalized(reference.size());
    for (std::size_t i = 0; i < reference.size(); ++i) {
        normalized[i] = reference[i] / sum;
    }
    return normalized;
}

/* {
  "責務": "対数の値（ロジット）から、最大値を引いてから指数を取り、合計1の方策にする（数値的に安定な softmax）",
  "引数": {
    "logits": "各手の対数の値"
  },
  "戻り値": "合計1の方策",
  "副作用": "なし",
  "エラー": "なし"
} */
Policy softmax(const std::vector<double>& logits) {
    double maximum = -std::numeric_limits<double>::infinity();
    for (double logit : logits) {
        maximum = std::max(maximum, logit);
    }
    Policy result(logits.size());
    double sum = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        result[i] = std::exp(logits[i] - maximum);
        sum += result[i];
    }
    for (double& probability : result) {
        probability /= sum;
    }
    return result;
}

/* {
  "責務": "2つの方策の最大の要素差を求める。収束判定に使う",
  "引数": {
    "lhs": "比較する一方の方策",
    "rhs": "比較するもう一方の方策"
  },
  "戻り値": "要素ごとの差の絶対値の最大",
  "副作用": "なし",
  "エラー": "なし"
} */
double max_change(const Policy& lhs, const Policy& rhs) {
    double change = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        change = std::max(change, std::fabs(lhs[i] - rhs[i]));
    }
    return change;
}

} // namespace

/* {
  "責務": "利得行列の要素を行と列で指定して読む",
  "引数": {
    "row": "行の番号",
    "col": "列の番号"
  },
  "戻り値": "利得",
  "副作用": "なし",
  "エラー": "範囲外なら std::out_of_range"
} */
double PayoffMatrix::at(std::size_t row, std::size_t col) const {
    if (row >= rows || col >= cols) {
        throw std::out_of_range("利得行列の添字が範囲外です");
    }
    return values[row * cols + col];
}

/* {
  "責務": "利得行列を検査して作る",
  "引数": {
    "rows": "行数",
    "cols": "列数",
    "values": "行優先の利得"
  },
  "戻り値": "検査済みの利得行列",
  "副作用": "なし",
  "エラー": "行数・列数が0、要素数の不一致、有限でない値で std::invalid_argument"
} */
PayoffMatrix make_payoff_matrix(std::size_t rows, std::size_t cols, std::vector<double> values) {
    if (rows == 0 || cols == 0) {
        throw std::invalid_argument("利得行列の行数と列数は1以上でなければなりません");
    }
    if (values.size() != rows * cols) {
        throw std::invalid_argument("利得行列の要素数が rows * cols と一致しません");
    }
    for (double value : values) {
        require_finite(value, "利得");
    }
    PayoffMatrix matrix;
    matrix.rows = rows;
    matrix.cols = cols;
    matrix.values = std::move(values);
    return matrix;
}

/* {
  "責務": "一様分布の方策を作る",
  "引数": {
    "size": "手の数"
  },
  "戻り値": "各要素が 1 / size の方策",
  "副作用": "なし",
  "エラー": "size が0なら std::invalid_argument"
} */
Policy uniform_policy(std::size_t size) {
    if (size == 0) {
        throw std::invalid_argument("手の数は1以上でなければなりません");
    }
    return Policy(size, 1.0 / static_cast<double>(size));
}

/* {
  "責務": "行プレイヤーの各手の、列プレイヤーの方策に対する期待利得 (A y)_i を求める",
  "引数": {
    "matrix": "利得行列",
    "col": "列プレイヤーの方策"
  },
  "戻り値": "行ごとの期待利得",
  "副作用": "なし",
  "エラー": "方策が不正なら std::invalid_argument"
} */
std::vector<double> row_payoffs(const PayoffMatrix& matrix, const Policy& col) {
    require_policy(col, matrix.cols, "列プレイヤーの方策");
    std::vector<double> payoffs(matrix.rows, 0.0);
    for (std::size_t i = 0; i < matrix.rows; ++i) {
        double sum = 0.0;
        for (std::size_t j = 0; j < matrix.cols; ++j) {
            sum += matrix.values[i * matrix.cols + j] * col[j];
        }
        payoffs[i] = sum;
    }
    return payoffs;
}

/* {
  "責務": "列プレイヤーの各手の、行プレイヤーの方策に対する期待利得 (x^T A)_j を求める",
  "引数": {
    "matrix": "利得行列",
    "row": "行プレイヤーの方策"
  },
  "戻り値": "列ごとの期待利得",
  "副作用": "なし",
  "エラー": "方策が不正なら std::invalid_argument"
} */
std::vector<double> col_payoffs(const PayoffMatrix& matrix, const Policy& row) {
    require_policy(row, matrix.rows, "行プレイヤーの方策");
    std::vector<double> payoffs(matrix.cols, 0.0);
    for (std::size_t j = 0; j < matrix.cols; ++j) {
        double sum = 0.0;
        for (std::size_t i = 0; i < matrix.rows; ++i) {
            sum += row[i] * matrix.values[i * matrix.cols + j];
        }
        payoffs[j] = sum;
    }
    return payoffs;
}

/* {
  "責務": "2つの方策の組での行プレイヤーの期待利得 x^T A y を求める",
  "引数": {
    "matrix": "利得行列",
    "row": "行プレイヤーの方策",
    "col": "列プレイヤーの方策"
  },
  "戻り値": "期待利得",
  "副作用": "なし",
  "エラー": "方策が不正なら std::invalid_argument"
} */
double expected_payoff(const PayoffMatrix& matrix, const Policy& row, const Policy& col) {
    require_policy(row, matrix.rows, "行プレイヤーの方策");
    const std::vector<double> payoffs = row_payoffs(matrix, col);
    double value = 0.0;
    for (std::size_t i = 0; i < matrix.rows; ++i) {
        value += row[i] * payoffs[i];
    }
    return value;
}

/* {
  "責務": "1つの行方策について、相手ごとの期待利得 x^T A y_k を順に求める",
  "引数": {
    "matrix": "利得行列",
    "row": "記録対象の行プレイヤーの方策",
    "opponents": "相手の列プレイヤーの方策の一覧"
  },
  "戻り値": "相手ごとの期待利得。opponents と同じ順序",
  "副作用": "なし",
  "エラー": "方策が不正なら std::invalid_argument"
} */
std::vector<double> matchup_payoffs(const PayoffMatrix& matrix, const Policy& row,
                                    const std::vector<Policy>& opponents) {
    require_policy(row, matrix.rows, "行プレイヤーの方策");
    std::vector<double> payoffs;
    payoffs.reserve(opponents.size());
    for (const Policy& opponent : opponents) {
        payoffs.push_back(expected_payoff(matrix, row, opponent));
    }
    return payoffs;
}

/* {
  "責務": "方策の組の搾取量 max_i (Ay)_i - x^T A y と x^T A y - min_j (x^T A)_j の和を求める",
  "引数": {
    "matrix": "利得行列",
    "row": "行プレイヤーの方策",
    "col": "列プレイヤーの方策"
  },
  "戻り値": "搾取量（0以上）",
  "副作用": "なし",
  "エラー": "方策が不正なら std::invalid_argument"
} */
double exploitability(const PayoffMatrix& matrix, const Policy& row, const Policy& col) {
    const double value = expected_payoff(matrix, row, col);
    const std::vector<double> row_best = row_payoffs(matrix, col);
    const std::vector<double> col_best = col_payoffs(matrix, row);
    const double row_gain = *std::max_element(row_best.begin(), row_best.end()) - value;
    const double col_gain = value - *std::min_element(col_best.begin(), col_best.end());
    /* 浮動小数点の誤差で負になった増分は0とみなす */
    return std::max(0.0, row_gain) + std::max(0.0, col_gain);
}

/* {
  "責務": "参照方策を基準に、2人零和ゲームの正則化ナッシュ均衡を不動点反復で求める",
  "引数": {
    "matrix": "利得行列",
    "row_reference": "行プレイヤーの参照方策（全要素が正）",
    "col_reference": "列プレイヤーの参照方策（全要素が正）",
    "options": "反復の設定"
  },
  "戻り値": "方策、搾取量、反復回数、収束の有無",
  "副作用": "なし",
  "エラー": "参照方策や設定値が不正なら std::invalid_argument"
} */
RegularizedNashResult solve_regularized_nash(const PayoffMatrix& matrix, const Policy& row_reference,
                                             const Policy& col_reference, const RegularizedNashOptions& options) {
    require_finite(options.regularization, "正則化の強さ");
    if (options.regularization <= 0.0) {
        throw std::invalid_argument("正則化の強さは0より大きくなければなりません");
    }
    if (!(options.step_size > 0.0 && options.step_size <= 1.0)) {
        throw std::invalid_argument("更新の重みは0より大きく1以下でなければなりません");
    }
    if (options.max_iterations == 0) {
        throw std::invalid_argument("反復の上限は1以上でなければなりません");
    }
    require_finite(options.tolerance, "収束の許容差");
    if (options.tolerance < 0.0) {
        throw std::invalid_argument("収束の許容差は0以上でなければなりません");
    }

    const Policy row_ref = normalized_reference(row_reference, matrix.rows, "行プレイヤーの参照方策");
    const Policy col_ref = normalized_reference(col_reference, matrix.cols, "列プレイヤーの参照方策");

    RegularizedNashResult result;
    result.row = row_ref;
    result.col = col_ref;
    const double tau = options.regularization;
    const double eta = options.step_size;

    for (std::size_t iteration = 0; iteration < options.max_iterations; ++iteration) {
        const std::vector<double> row_best = row_payoffs(matrix, result.col);
        const std::vector<double> col_best = col_payoffs(matrix, result.row);

        /* 行は利得を最大化し、列は利得を最小化する。どちらも参照方策からのずれを罰する */
        std::vector<double> row_logits(matrix.rows);
        for (std::size_t i = 0; i < matrix.rows; ++i) {
            row_logits[i] = (1.0 - eta) * std::log(result.row[i]) + eta * (std::log(row_ref[i]) + row_best[i] / tau);
        }
        std::vector<double> col_logits(matrix.cols);
        for (std::size_t j = 0; j < matrix.cols; ++j) {
            col_logits[j] = (1.0 - eta) * std::log(result.col[j]) + eta * (std::log(col_ref[j]) - col_best[j] / tau);
        }

        Policy next_row = softmax(row_logits);
        Policy next_col = softmax(col_logits);
        const double change = std::max(max_change(result.row, next_row), max_change(result.col, next_col));
        result.row = std::move(next_row);
        result.col = std::move(next_col);
        result.iterations = iteration + 1;
        if (change <= options.tolerance) {
            result.converged = true;
            break;
        }
    }

    result.exploitability = exploitability(matrix, result.row, result.col);
    return result;
}

/* {
  "責務": "相手の名前が空でなく、互いに重複しないことを確かめる",
  "引数": {
    "names": "相手の名前の一覧"
  },
  "戻り値": "なし（不正なら例外）",
  "副作用": "なし",
  "エラー": "空の名前、または重複があれば std::invalid_argument を投げる"
} */
namespace {

void require_unique_names(const std::vector<std::string>& names) {
    std::set<std::string> seen;
    for (const std::string& name : names) {
        if (name.empty()) {
            throw std::invalid_argument("相手の名前が空です");
        }
        if (!seen.insert(name).second) {
            throw std::invalid_argument("相手の名前が重複しています: " + name);
        }
    }
}

} /* namespace */

ExploitabilityRecord make_exploitability_record(const std::string& policy_name, const PayoffMatrix& matrix,
                                                const Policy& row, const Policy& col,
                                                const std::vector<std::string>& opponent_names,
                                                const std::vector<Policy>& opponents) {
    if (policy_name.empty()) {
        throw std::invalid_argument("記録対象の方策の名前が空です");
    }
    if (opponent_names.size() != opponents.size()) {
        throw std::invalid_argument("相手の名前と方策の数が一致しません");
    }
    require_unique_names(opponent_names);

    ExploitabilityRecord record;
    record.policy_name = policy_name;
    record.exploitability = exploitability(matrix, row, col);
    record.opponent_names = opponent_names;
    record.matchup = matchup_payoffs(matrix, row, opponents);
    return record;
}

} /* namespace kadoka::regularized_nash */
