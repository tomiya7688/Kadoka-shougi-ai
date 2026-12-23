#include "kadoka/deep_cfr/regret_matching.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::deep_cfr {

namespace {

// 後悔の列から一様分布を作る。全て0以下のときの退避先として使う。
std::vector<double> uniform_strategy(std::size_t count) {
    return std::vector<double>(count, 1.0 / static_cast<double>(count));
}

// 戦略和を正規化する。和が0なら一様分布を返す。
std::vector<double> normalize_or_uniform(const std::vector<double>& weights) {
    double total = 0.0;
    for (double weight : weights) {
        total += weight;
    }
    if (total <= 0.0) {
        return uniform_strategy(weights.size());
    }
    std::vector<double> result(weights.size());
    for (std::size_t i = 0; i < weights.size(); ++i) {
        result[i] = weights[i] / total;
    }
    return result;
}

} // namespace

RegretMatchingNode::RegretMatchingNode(std::size_t action_count)
    : cumulative_regret_(action_count, 0.0), strategy_sum_(action_count, 0.0) {
    if (action_count == 0) {
        throw std::invalid_argument("RegretMatchingNode: action_count は 1 以上が必要です");
    }
}

std::size_t RegretMatchingNode::action_count() const {
    return cumulative_regret_.size();
}

std::vector<double> RegretMatchingNode::current_strategy() const {
    return regret_matching_strategy(cumulative_regret_);
}

std::vector<double> RegretMatchingNode::average_strategy() const {
    return normalize_or_uniform(strategy_sum_);
}

double RegretMatchingNode::accumulate(std::span<const double> action_values, double reach) {
    if (action_values.size() != cumulative_regret_.size()) {
        throw std::invalid_argument("RegretMatchingNode::accumulate: action_values の長さが行動数と一致しません");
    }
    if (reach < 0.0) {
        throw std::invalid_argument("RegretMatchingNode::accumulate: reach は 0 以上が必要です");
    }
    // 更新前の累積後悔から求めた戦略で、ノード価値を評価する。
    const std::vector<double> strategy = current_strategy();
    double node_value = 0.0;
    for (std::size_t a = 0; a < strategy.size(); ++a) {
        node_value += strategy[a] * action_values[a];
    }
    for (std::size_t a = 0; a < strategy.size(); ++a) {
        cumulative_regret_[a] += reach * (action_values[a] - node_value);
        strategy_sum_[a] += reach * strategy[a];
    }
    return node_value;
}

std::vector<double> RegretMatchingNode::cumulative_regret() const {
    return cumulative_regret_;
}

std::vector<double> regret_matching_strategy(std::span<const double> regrets) {
    if (regrets.empty()) {
        throw std::invalid_argument("regret_matching_strategy: regrets は空にできません");
    }
    std::vector<double> positive(regrets.size(), 0.0);
    double total = 0.0;
    for (std::size_t a = 0; a < regrets.size(); ++a) {
        positive[a] = std::max(regrets[a], 0.0);
        total += positive[a];
    }
    if (total <= 0.0) {
        return uniform_strategy(regrets.size());
    }
    for (double& value : positive) {
        value /= total;
    }
    return positive;
}

MatrixGameSolution solve_zero_sum_matrix_game(const std::vector<std::vector<double>>& payoff, std::size_t iterations) {
    if (payoff.empty() || payoff.front().empty()) {
        throw std::invalid_argument("solve_zero_sum_matrix_game: payoff は空にできません");
    }
    const std::size_t rows = payoff.size();
    const std::size_t cols = payoff.front().size();
    for (const auto& row : payoff) {
        if (row.size() != cols) {
            throw std::invalid_argument("solve_zero_sum_matrix_game: payoff が矩形ではありません");
        }
    }
    if (iterations == 0) {
        throw std::invalid_argument("solve_zero_sum_matrix_game: iterations は 1 以上が必要です");
    }

    RegretMatchingNode row_node(rows);
    RegretMatchingNode col_node(cols);
    std::vector<double> row_values(rows, 0.0);
    std::vector<double> col_values(cols, 0.0);

    for (std::size_t t = 0; t < iterations; ++t) {
        const std::vector<double> x = row_node.current_strategy();
        const std::vector<double> y = col_node.current_strategy();
        // 行プレイヤーの各行動の価値は A·y。
        for (std::size_t i = 0; i < rows; ++i) {
            double value = 0.0;
            for (std::size_t j = 0; j < cols; ++j) {
                value += payoff[i][j] * y[j];
            }
            row_values[i] = value;
        }
        // 列プレイヤーは利得が -A なので、各列動作の価値は -xᵀA。
        for (std::size_t j = 0; j < cols; ++j) {
            double value = 0.0;
            for (std::size_t i = 0; i < rows; ++i) {
                value += payoff[i][j] * x[i];
            }
            col_values[j] = -value;
        }
        row_node.accumulate(row_values);
        col_node.accumulate(col_values);
    }

    MatrixGameSolution solution;
    solution.row_average_strategy = row_node.average_strategy();
    solution.column_average_strategy = col_node.average_strategy();
    const auto& x_bar = solution.row_average_strategy;
    const auto& y_bar = solution.column_average_strategy;

    // 平均戦略同士のゲーム値 x̄ᵀ A ȳ と、各側の最適応答の価値を求める。
    double best_row_response = -1.0e300;
    for (std::size_t i = 0; i < rows; ++i) {
        double value = 0.0;
        for (std::size_t j = 0; j < cols; ++j) {
            value += payoff[i][j] * y_bar[j];
        }
        best_row_response = std::max(best_row_response, value);
    }
    double best_col_response = 1.0e300;
    for (std::size_t j = 0; j < cols; ++j) {
        double value = 0.0;
        for (std::size_t i = 0; i < rows; ++i) {
            value += payoff[i][j] * x_bar[i];
        }
        best_col_response = std::min(best_col_response, value);
    }
    double value = 0.0;
    for (std::size_t i = 0; i < rows; ++i) {
        for (std::size_t j = 0; j < cols; ++j) {
            value += x_bar[i] * payoff[i][j] * y_bar[j];
        }
    }
    solution.game_value = value;
    solution.exploitability = (best_row_response - best_col_response) / 2.0;
    return solution;
}

} // namespace kadoka::deep_cfr
