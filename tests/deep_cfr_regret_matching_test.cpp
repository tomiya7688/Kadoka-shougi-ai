#undef NDEBUG
#include "kadoka/deep_cfr/regret_matching.hpp"

#include <cassert>
#include <cmath>
#include <stdexcept>
#include <vector>

using namespace kadoka::deep_cfr;

namespace {

// {
//   責務: [near: 2つの実数が許容誤差内で等しいかを判定する],
//   引数: [lhs: 比較する一方] [rhs: 比較するもう一方] [tolerance: 許容誤差],
//   戻り値: [許容誤差内ならtrue]
// }
bool near(double lhs, double rhs, double tolerance) {
    return std::fabs(lhs - rhs) <= tolerance;
}

// {
//   責務: [test_regret_matching_strategy: 正の後悔の比例配分と、全て非正時の一様分布を検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_regret_matching_strategy() {
    const std::vector<double> regrets{1.0, 3.0, 0.0, -2.0};
    const auto strategy = regret_matching_strategy(regrets);
    assert(near(strategy[0], 0.25, 1e-12));
    assert(near(strategy[1], 0.75, 1e-12));
    assert(near(strategy[2], 0.0, 1e-12));
    assert(near(strategy[3], 0.0, 1e-12));

    const std::vector<double> all_negative{-1.0, 0.0, -3.0};
    const auto uniform = regret_matching_strategy(all_negative);
    for (double probability : uniform) {
        assert(near(probability, 1.0 / 3.0, 1e-12));
    }

    bool threw = false;
    try {
        regret_matching_strategy(std::vector<double>{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
}

// {
//   責務: [test_node_update: 1回の更新で後悔と戦略和が式どおりに変わることを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_node_update() {
    RegretMatchingNode node(2);
    assert(node.action_count() == 2);
    // 初期戦略は一様。価値 [1, 0] なら、ノード価値は 0.5。
    const double value = node.accumulate(std::vector<double>{1.0, 0.0});
    assert(near(value, 0.5, 1e-12));
    const auto regret = node.cumulative_regret();
    assert(near(regret[0], 0.5, 1e-12));
    assert(near(regret[1], -0.5, 1e-12));
    // 累積後悔 [0.5, -0.5] から、次の戦略は [1, 0]。
    const auto next = node.current_strategy();
    assert(near(next[0], 1.0, 1e-12));
    assert(near(next[1], 0.0, 1e-12));
    // 平均戦略は更新前の戦略 [0.5, 0.5] の和から一様になる。
    const auto average = node.average_strategy();
    assert(near(average[0], 0.5, 1e-12));
    assert(near(average[1], 0.5, 1e-12));

    bool threw = false;
    try {
        node.accumulate(std::vector<double>{1.0});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);

    threw = false;
    try {
        node.accumulate(std::vector<double>{1.0, 0.0}, -1.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);

    threw = false;
    try {
        RegretMatchingNode empty(0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
}

// {
//   責務: [test_rock_paper_scissors: じゃんけんの自己対戦で平均戦略が一様な均衡に収束することを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_rock_paper_scissors() {
    // 行プレイヤー視点の利得。0=グー、1=チョキ、2=パー。勝ち 1、負け -1、あいこ 0。
    const std::vector<std::vector<double>> payoff{
        {0.0, 1.0, -1.0},
        {-1.0, 0.0, 1.0},
        {1.0, -1.0, 0.0},
    };
    const auto solution = solve_zero_sum_matrix_game(payoff, 20000);
    assert(solution.exploitability >= 0.0);
    assert(solution.exploitability < 0.02);
    assert(std::fabs(solution.game_value) < 0.01);
    for (double probability : solution.row_average_strategy) {
        assert(near(probability, 1.0 / 3.0, 0.02));
    }
    for (double probability : solution.column_average_strategy) {
        assert(near(probability, 1.0 / 3.0, 0.02));
    }
}

// {
//   責務: [test_nonsymmetric_2x2: 鞍点を持たない2x2ゲームで既知のゲーム値 1 に収束することを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_nonsymmetric_2x2() {
    // ゲーム値 = (ad - bc) / (a + d - b - c) = (12 - 2) / (3 + 4 + 1 + 2) = 1。鞍点なし。
    const std::vector<std::vector<double>> payoff{
        {3.0, -1.0},
        {-2.0, 4.0},
    };
    const auto solution = solve_zero_sum_matrix_game(payoff, 20000);
    assert(solution.exploitability < 0.02);
    assert(near(solution.game_value, 1.0, 0.02));
}

// {
//   責務: [test_invalid_matrix_game_input: 不正な行列ゲームの入力が例外になることを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_invalid_matrix_game_input() {
    bool threw = false;
    try {
        solve_zero_sum_matrix_game(std::vector<std::vector<double>>{}, 10);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);

    threw = false;
    try {
        solve_zero_sum_matrix_game(std::vector<std::vector<double>>{{1.0, 2.0}, {3.0}}, 10);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);

    threw = false;
    try {
        solve_zero_sum_matrix_game(std::vector<std::vector<double>>{{1.0}}, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
}

} // namespace

int main() {
    test_regret_matching_strategy();
    test_node_update();
    test_rock_paper_scissors();
    test_nonsymmetric_2x2();
    test_invalid_matrix_game_input();
    return 0;
}
