#include "kadoka/regularized_nash/regularized_nash.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::regularized_nash {

namespace {

/* {
  "責務": {
    "require_finite": "値が有限であることを検証する"
  },
  "処理": [
    "NaN と無限大を弾く"
  ],
  "引数": {
    "value": "検証する値",
    "what": "エラー文に出す名前"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "有限でなければ std::invalid_argument"
  ]
} */
void require_finite(double value, const char* what) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(what) + " は有限な値である必要があります");
    }
}

/* {
  "責務": {
    "require_policy_shape": "方策の長さと要素（非負・有限）を検証する"
  },
  "処理": [
    "長さが期待値と一致することを確認する",
    "各要素が0以上の有限値であることを確認する"
  ],
  "引数": {
    "policy": "検証する方策",
    "expected": "期待される長さ"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "長さ不一致、負、または非有限の要素があれば std::invalid_argument"
  ]
} */
void require_policy_shape(std::span<const double> policy, std::size_t expected) {
    if (policy.size() != expected) {
        throw std::invalid_argument("方策の長さが手の数と一致しません");
    }
    for (double p : policy) {
        if (!std::isfinite(p) || p < 0.0) {
            throw std::invalid_argument("方策の要素は0以上の有限値である必要があります");
        }
    }
}

/* {
  "責務": {
    "require_step_and_regularization": "刻み α と正則化 η が正で、積が1未満であることを検証する"
  },
  "処理": [
    "α と η が有限で正であることを確認する",
    "αη < 1 を確認する（1 - αη > 0 により更新が安定する）"
  ],
  "引数": {
    "step_size": "刻み α",
    "regularization": "正則化 η"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "範囲外なら std::invalid_argument"
  ]
} */
void require_step_and_regularization(double step_size, double regularization) {
    require_finite(step_size, "step_size");
    require_finite(regularization, "regularization");
    if (step_size <= 0.0 || regularization <= 0.0) {
        throw std::invalid_argument("step_size と regularization は正である必要があります");
    }
    if (step_size * regularization >= 1.0) {
        throw std::invalid_argument("step_size * regularization は1未満である必要があります");
    }
}

} // namespace

MatrixGame::MatrixGame(std::size_t rows, std::size_t cols, std::vector<double> payoff)
    : rows_(rows), cols_(cols), payoff_(std::move(payoff)) {
    if (rows_ == 0 || cols_ == 0) {
        throw std::invalid_argument("行列ゲームの手の数は1以上である必要があります");
    }
    if (payoff_.size() != rows_ * cols_) {
        throw std::invalid_argument("利得の要素数が行数と列数の積と一致しません");
    }
    for (double v : payoff_) {
        require_finite(v, "利得");
    }
}

std::size_t MatrixGame::rows() const {
    return rows_;
}

std::size_t MatrixGame::cols() const {
    return cols_;
}

double MatrixGame::at(std::size_t row, std::size_t col) const {
    if (row >= rows_ || col >= cols_) {
        throw std::out_of_range("利得の添字が範囲外です");
    }
    return payoff_[row * cols_ + col];
}

std::vector<double> MatrixGame::row_action_values(std::span<const double> col_policy) const {
    require_policy_shape(col_policy, cols_);
    std::vector<double> values(rows_, 0.0);
    for (std::size_t r = 0; r < rows_; ++r) {
        double sum = 0.0;
        for (std::size_t c = 0; c < cols_; ++c) {
            sum += payoff_[r * cols_ + c] * col_policy[c];
        }
        values[r] = sum;
    }
    return values;
}

std::vector<double> MatrixGame::col_action_values(std::span<const double> row_policy) const {
    require_policy_shape(row_policy, rows_);
    std::vector<double> values(cols_, 0.0);
    for (std::size_t c = 0; c < cols_; ++c) {
        double sum = 0.0;
        for (std::size_t r = 0; r < rows_; ++r) {
            sum += row_policy[r] * payoff_[r * cols_ + c];
        }
        values[c] = sum;
    }
    return values;
}

double exploitability(const MatrixGame& game, std::span<const double> row_policy, std::span<const double> col_policy) {
    // row 側の最善応手の利得から、row 方策の期待利得を引いた分が row の搾取量。
    const std::vector<double> row_values = game.row_action_values(col_policy);
    const std::vector<double> col_values = game.col_action_values(row_policy);
    const double best_row = *std::max_element(row_values.begin(), row_values.end());
    const double best_col = *std::min_element(col_values.begin(), col_values.end());
    // 最善応手の利得は row の期待利得の上限、col の最善損失は下限なので差は非負。
    double exploit = best_row - best_col;
    if (exploit < 0.0) {
        // 浮動小数の丸めで負になった場合だけ0へ寄せる。
        exploit = 0.0;
    }
    return exploit;
}

std::vector<double> softmax(std::span<const double> logits) {
    if (logits.empty()) {
        throw std::invalid_argument("softmax の入力は空であってはいけません");
    }
    for (double v : logits) {
        require_finite(v, "ロジット");
    }
    const double peak = *std::max_element(logits.begin(), logits.end());
    std::vector<double> policy(logits.size(), 0.0);
    double total = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        policy[i] = std::exp(logits[i] - peak);
        total += policy[i];
    }
    for (double& p : policy) {
        p /= total;
    }
    return policy;
}

std::vector<double> regularized_logit_update(std::span<const double> logits, std::span<const double> reference_logits,
                                             std::span<const double> action_values, double step_size,
                                             double regularization) {
    require_step_and_regularization(step_size, regularization);
    if (logits.empty() || reference_logits.size() != logits.size() || action_values.size() != logits.size()) {
        throw std::invalid_argument("ロジット・参照・価値の長さが一致しません");
    }
    for (std::size_t i = 0; i < logits.size(); ++i) {
        require_finite(logits[i], "ロジット");
        require_finite(reference_logits[i], "参照ロジット");
        require_finite(action_values[i], "価値");
    }
    // π' ∝ π^(1-αη) ρ^(αη) exp(α q) の対数形。定数項は softmax で消えるので省く。
    const double keep = 1.0 - step_size * regularization;
    const double pull = step_size * regularization;
    std::vector<double> next(logits.size(), 0.0);
    for (std::size_t i = 0; i < logits.size(); ++i) {
        next[i] = keep * logits[i] + pull * reference_logits[i] + step_size * action_values[i];
    }
    return next;
}

RegularizedNashResult solve_regularized_nash(const MatrixGame& game, const RegularizedNashConfig& config) {
    require_step_and_regularization(config.step_size, config.regularization);
    if (config.reference_reset_interval == 0) {
        throw std::invalid_argument("reference_reset_interval は1以上である必要があります");
    }
    if (config.max_iterations == 0) {
        throw std::invalid_argument("max_iterations は1以上である必要があります");
    }
    require_finite(config.tolerance, "tolerance");
    if (config.tolerance < 0.0) {
        throw std::invalid_argument("tolerance は0以上である必要があります");
    }

    const std::size_t rows = game.rows();
    const std::size_t cols = game.cols();
    // 両側を一様方策（ロジットは0）で始める。参照方策も一様。
    std::vector<double> row_logits(rows, 0.0);
    std::vector<double> col_logits(cols, 0.0);
    std::vector<double> row_reference(rows, 0.0);
    std::vector<double> col_reference(cols, 0.0);
    std::vector<double> row_sum(rows, 0.0);
    std::vector<double> col_sum(cols, 0.0);
    std::size_t visits = 0;

    std::size_t t = 0;
    for (; t < config.max_iterations; ++t) {
        // 外側の反復: 一定間隔で参照方策を現在の方策へ置き換える。
        if (t > 0 && t % config.reference_reset_interval == 0) {
            row_reference = row_logits;
            col_reference = col_logits;
        }
        const std::vector<double> row_policy = softmax(row_logits);
        const std::vector<double> col_policy = softmax(col_logits);
        for (std::size_t r = 0; r < rows; ++r) {
            row_sum[r] += row_policy[r];
        }
        for (std::size_t c = 0; c < cols; ++c) {
            col_sum[c] += col_policy[c];
        }
        ++visits;

        // 収束の確認: 最終方策の搾取可能性が許容以下なら止める。
        if (exploitability(game, row_policy, col_policy) <= config.tolerance) {
            break;
        }

        // 同時更新。row は A y を最大化、col は -(x^T A) を最大化（x^T A を最小化）。
        const std::vector<double> row_values = game.row_action_values(col_policy);
        std::vector<double> col_values = game.col_action_values(row_policy);
        for (double& v : col_values) {
            v = -v;
        }
        row_logits =
            regularized_logit_update(row_logits, row_reference, row_values, config.step_size, config.regularization);
        col_logits =
            regularized_logit_update(col_logits, col_reference, col_values, config.step_size, config.regularization);
    }

    RegularizedNashResult result;
    result.row_policy = softmax(row_logits);
    result.col_policy = softmax(col_logits);
    result.row_average.assign(rows, 0.0);
    result.col_average.assign(cols, 0.0);
    const double count = static_cast<double>(visits);
    for (std::size_t r = 0; r < rows; ++r) {
        result.row_average[r] = row_sum[r] / count;
    }
    for (std::size_t c = 0; c < cols; ++c) {
        result.col_average[c] = col_sum[c] / count;
    }
    result.exploitability = exploitability(game, result.row_policy, result.col_policy);
    result.average_exploitability = exploitability(game, result.row_average, result.col_average);
    result.iterations = t;
    result.converged = result.exploitability <= config.tolerance;
    return result;
}

} // namespace kadoka::regularized_nash
