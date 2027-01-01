#include "kadoka/regularized_nash/regularized_nash.hpp"

#include <cmath>
#include <cstddef>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::regularized_nash::col_payoffs;
using kadoka::regularized_nash::expected_payoff;
using kadoka::regularized_nash::exploitability;
using kadoka::regularized_nash::make_payoff_matrix;
using kadoka::regularized_nash::matchup_payoffs;
using kadoka::regularized_nash::PayoffMatrix;
using kadoka::regularized_nash::Policy;
using kadoka::regularized_nash::RegularizedNashOptions;
using kadoka::regularized_nash::RegularizedNashResult;
using kadoka::regularized_nash::row_payoffs;
using kadoka::regularized_nash::solve_regularized_nash;
using kadoka::regularized_nash::uniform_policy;

/* {
  "責務": "条件が偽なら、理由を付けて失敗にする（Releaseビルドでも検証する）",
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時に出す理由"
  },
  "戻り値": "なし（偽なら例外）",
  "副作用": "なし",
  "エラー": "condition が偽なら std::runtime_error を投げる"
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "2つの値が許容差以内で等しいことを確かめる",
  "引数": {
    "actual": "実際の値",
    "expected": "期待する値",
    "message": "失敗時に出す理由"
  },
  "戻り値": "なし（差が大きければ例外）",
  "副作用": "なし",
  "エラー": "差が 1e-6 を超えると std::runtime_error を投げる"
} */
void require_near(double actual, double expected, const std::string& message) {
    require(std::fabs(actual - expected) <= 1e-6,
            message + "（実際 " + std::to_string(actual) + "、期待 " + std::to_string(expected) + "）");
}

/* {
  "責務": "関数が std::invalid_argument を投げることを確かめる",
  "引数": {
    "action": "試す処理"
  },
  "戻り値": "なし（投げなければ例外）",
  "副作用": "なし",
  "エラー": "投げなければ std::runtime_error を投げる"
} */
template <typename Action> void expect_invalid(Action&& action, const std::string& message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, message);
}

/* {
  "責務": "マッチングペニーの利得行列（行が最大化）を作る",
  "引数": {},
  "戻り値": "2x2の利得行列",
  "副作用": "なし",
  "エラー": "なし"
} */
PayoffMatrix matching_pennies() {
    return make_payoff_matrix(2, 2, {1.0, -1.0, -1.0, 1.0});
}

/* {
  "責務": "じゃんけんの利得行列（行が最大化）を作る",
  "引数": {},
  "戻り値": "3x3の利得行列",
  "副作用": "なし",
  "エラー": "なし"
} */
PayoffMatrix rock_paper_scissors() {
    return make_payoff_matrix(3, 3, {0.0, -1.0, 1.0, 1.0, 0.0, -1.0, -1.0, 1.0, 0.0});
}

/* {
  "責務": "利得の読み取りと期待利得、最善応答の利得を手計算と比べる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら std::runtime_error"
} */
void test_payoff_reading() {
    const PayoffMatrix matrix = matching_pennies();
    require_near(matrix.at(0, 1), -1.0, "利得の読み取りが一致しない");
    const std::vector<double> rows = row_payoffs(matrix, {1.0, 0.0});
    require_near(rows[0], 1.0, "行の期待利得が一致しない");
    require_near(rows[1], -1.0, "行の期待利得が一致しない");
    const std::vector<double> cols = col_payoffs(matrix, {1.0, 0.0});
    require_near(cols[0], 1.0, "列の期待利得が一致しない");
    require_near(cols[1], -1.0, "列の期待利得が一致しない");
    require_near(expected_payoff(matrix, {0.5, 0.5}, {0.25, 0.75}), 0.0, "期待利得が一致しない");
}

/* {
  "責務": "搾取量が手計算と一致し、ナッシュ均衡の組で0になることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら std::runtime_error"
} */
void test_exploitability() {
    const PayoffMatrix matrix = matching_pennies();
    require_near(exploitability(matrix, uniform_policy(2), uniform_policy(2)), 0.0, "均衡の搾取量が0にならない");
    /* 純粋な手の組では、列の最善応答への増分が2になる */
    require_near(exploitability(matrix, {1.0, 0.0}, {1.0, 0.0}), 2.0, "純粋な手の搾取量が一致しない");
}

/* {
  "責務": "参照方策が一様で対称なじゃんけんでは、一様な均衡に収束し搾取量が0になることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "収束しない、または値が一様からずれれば std::runtime_error"
} */
void test_symmetric_convergence() {
    const PayoffMatrix matrix = rock_paper_scissors();
    RegularizedNashOptions options;
    options.regularization = 0.5;
    const RegularizedNashResult result = solve_regularized_nash(matrix, uniform_policy(3), uniform_policy(3), options);
    require(result.converged, "じゃんけんの反復が収束しない");
    for (double probability : result.row) {
        require_near(probability, 1.0 / 3.0, "じゃんけんの行方策が一様にならない");
    }
    require(result.exploitability < 1e-9, "じゃんけんの搾取量が0にならない");
}

/* {
  "責務": "偏った参照方策から出発しても、不動点の関係 x ∝ 参照 * exp(Ay/τ) と y ∝ 参照 * exp(-A^T x/τ) が成り立つことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不動点の関係が成り立たなければ std::runtime_error"
} */
void test_fixed_point_relation() {
    const PayoffMatrix matrix = matching_pennies();
    const Policy row_ref = {0.7, 0.3};
    const Policy col_ref = {0.5, 0.5};
    const double tau = 1.0;
    RegularizedNashOptions options;
    options.regularization = tau;
    const RegularizedNashResult result = solve_regularized_nash(matrix, row_ref, col_ref, options);
    require(result.converged, "偏った参照方策の反復が収束しない");

    const std::vector<double> row_best = row_payoffs(matrix, result.col);
    const std::vector<double> col_best = col_payoffs(matrix, result.row);
    double row_norm = 0.0;
    double col_norm = 0.0;
    std::vector<double> row_expected(2);
    std::vector<double> col_expected(2);
    for (std::size_t i = 0; i < 2; ++i) {
        row_expected[i] = row_ref[i] * std::exp(row_best[i] / tau);
        col_expected[i] = col_ref[i] * std::exp(-col_best[i] / tau);
        row_norm += row_expected[i];
        col_norm += col_expected[i];
    }
    for (std::size_t i = 0; i < 2; ++i) {
        require_near(result.row[i], row_expected[i] / row_norm, "行方策が不動点の関係を満たさない");
        require_near(result.col[i], col_expected[i] / col_norm, "列方策が不動点の関係を満たさない");
    }
}

/* {
  "責務": "正則化を弱めるほど、元のゲームの搾取量が小さくなることを確かめる（不動点が均衡へ近づく）",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "弱めた場合に搾取量が減らなければ std::runtime_error"
} */
void test_weaker_regularization_is_less_exploitable() {
    const PayoffMatrix matrix = rock_paper_scissors();
    const Policy skewed = {0.5, 0.3, 0.2};
    RegularizedNashOptions strong;
    strong.regularization = 1.0;
    RegularizedNashOptions weak;
    weak.regularization = 0.2;
    const RegularizedNashResult strong_result = solve_regularized_nash(matrix, skewed, skewed, strong);
    const RegularizedNashResult weak_result = solve_regularized_nash(matrix, skewed, skewed, weak);
    require(strong_result.converged && weak_result.converged, "偏った参照方策の反復が収束しない");
    require(weak_result.exploitability < strong_result.exploitability, "正則化を弱めても搾取量が減らない");
}

/* {
  "責務": "対戦相性（相手ごとの期待利得）が手計算と一致し、相手の並びと同じ順で返ることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致なら std::runtime_error"
} */
void test_matchup_payoffs() {
    const PayoffMatrix matrix = matching_pennies();
    const std::vector<Policy> opponents = {{1.0, 0.0}, {0.0, 1.0}, {0.5, 0.5}};
    const std::vector<double> payoffs = matchup_payoffs(matrix, {1.0, 0.0}, opponents);
    require(payoffs.size() == 3, "対戦相性の件数が相手の数と一致しない");
    require_near(payoffs[0], 1.0, "相手0に対する期待利得が一致しない");
    require_near(payoffs[1], -1.0, "相手1に対する期待利得が一致しない");
    require_near(payoffs[2], 0.0, "相手2に対する期待利得が一致しない");
    require(matchup_payoffs(matrix, {1.0, 0.0}, {}).empty(), "相手が空のときに空でない結果になった");
    expect_invalid([&] { matchup_payoffs(matrix, {0.5, 0.2}, opponents); }, "合計が1でない行方策が拒否されない");
    expect_invalid([&] { matchup_payoffs(matrix, {1.0, 0.0}, {{1.0}}); }, "要素数の違う相手が拒否されない");
}

/* {
  "責務": "入力の検査（利得行列、方策、設定値）が不正な値を拒否することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ std::runtime_error"
} */
void test_invalid_inputs_are_rejected() {
    expect_invalid([] { make_payoff_matrix(0, 2, {}); }, "空の行数が拒否されない");
    expect_invalid([] { make_payoff_matrix(2, 2, {1.0, 2.0, 3.0}); }, "要素数の不一致が拒否されない");
    expect_invalid([] { make_payoff_matrix(1, 1, {std::nan("")}); }, "NaN の利得が拒否されない");
    expect_invalid([] { uniform_policy(0); }, "手数0の方策が拒否されない");
    expect_invalid([] { exploitability(matching_pennies(), {0.5, 0.2}, {0.5, 0.5}); },
                   "合計が1でない方策が拒否されない");
    expect_invalid([] { row_payoffs(matching_pennies(), {1.0}); }, "要素数の違う方策が拒否されない");

    const PayoffMatrix matrix = matching_pennies();
    expect_invalid([&] { solve_regularized_nash(matrix, {1.0, 0.0}, uniform_policy(2)); },
                   "0を含む参照方策が拒否されない");
    RegularizedNashOptions zero_tau;
    zero_tau.regularization = 0.0;
    expect_invalid([&] { solve_regularized_nash(matrix, uniform_policy(2), uniform_policy(2), zero_tau); },
                   "正則化0が拒否されない");
    RegularizedNashOptions big_step;
    big_step.step_size = 1.5;
    expect_invalid([&] { solve_regularized_nash(matrix, uniform_policy(2), uniform_policy(2), big_step); },
                   "重みの範囲外が拒否されない");
    RegularizedNashOptions no_iteration;
    no_iteration.max_iterations = 0;
    expect_invalid([&] { solve_regularized_nash(matrix, uniform_policy(2), uniform_policy(2), no_iteration); },
                   "反復上限0が拒否されない");

    bool out_of_range = false;
    try {
        (void)matrix.at(2, 0);
    } catch (const std::out_of_range&) {
        out_of_range = true;
    }
    require(out_of_range, "範囲外の添字が拒否されない");
}

/* {
  "責務": "じゃんけんで、記録の搾取量と対戦相性が手計算の値と一致し、不正な名前が拒否されることを確かめる",
  "引数": "なし",
  "戻り値": "なし（不一致なら例外）",
  "副作用": "なし",
  "エラー": "値が一致しない、または不正な入力が拒否されない場合は std::runtime_error を投げる"
} */
void test_exploitability_record() {
    const PayoffMatrix matrix = rock_paper_scissors();
    const Policy rock = {1.0, 0.0, 0.0};
    const Policy paper = {0.0, 1.0, 0.0};
    const Policy uniform = uniform_policy(3);

    /* 行は石のみ、列は一様。搾取量は手計算で 1、相手ごとの対戦相性は 0（一様）と -1（紙）*/
    const auto record = kadoka::regularized_nash::make_exploitability_record("rock", matrix, rock, uniform,
                                                                             {"uniform", "paper"}, {uniform, paper});
    require(record.policy_name == "rock", "方策名が記録されない");
    require_near(record.exploitability, 1.0, "記録の搾取量が手計算と一致しない");
    require(record.opponent_names == std::vector<std::string>({"uniform", "paper"}), "相手の名前の順序が保たれない");
    require(record.matchup.size() == 2, "対戦相性の要素数が一致しない");
    require_near(record.matchup[0], 0.0, "一様な相手との対戦相性が手計算と一致しない");
    require_near(record.matchup[1], -1.0, "紙の相手との対戦相性が手計算と一致しない");

    expect_invalid([&] { kadoka::regularized_nash::make_exploitability_record("", matrix, rock, uniform, {}, {}); },
                   "空の方策名が拒否されない");
    expect_invalid(
        [&] { kadoka::regularized_nash::make_exploitability_record("rock", matrix, rock, uniform, {"a"}, {}); },
        "名前と方策の数の不一致が拒否されない");
    expect_invalid(
        [&] { kadoka::regularized_nash::make_exploitability_record("rock", matrix, rock, uniform, {""}, {paper}); },
        "空の相手の名前が拒否されない");
    expect_invalid(
        [&] {
            kadoka::regularized_nash::make_exploitability_record("rock", matrix, rock, uniform, {"a", "a"},
                                                                 {paper, paper});
        },
        "重複した相手の名前が拒否されない");
}

} /* namespace */

int main() {
    try {
        test_payoff_reading();
        test_exploitability();
        test_symmetric_convergence();
        test_fixed_point_relation();
        test_matchup_payoffs();
        test_exploitability_record();
        test_weaker_regularization_is_less_exploitable();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "regularized_nash テスト失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "regularized_nash テスト成功\n";
    return 0;
}
