#include "kadoka/league/nash_averaging.hpp"

#include <cmath>
#include <cstddef>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

/* {
  "責務": "expect: 失敗した契約検証を理由と共に例外へ変換し、テストを失敗させる",
  "引数": {"condition": "成立を期待する条件", "message": "失敗理由"}
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの実数が許容誤差内で一致するか判定する",
  "引数": {"a": "比較する値", "b": "比較する値", "tolerance": "許容誤差（#239）"},
  "戻り値": "差が許容誤差以下なら true"
} */
bool near(double a, double b, double tolerance = 1e-9) {
    return std::abs(a - b) <= tolerance;
}

/* {
  "責務": "make_rock_paper_scissors: 1勝0敗の3すくみ（A>B>C>A）の勝率行列を作る",
  "戻り値": "3×3 の勝率行列"
} */
std::vector<std::vector<double>> make_rock_paper_scissors() {
    return {{0.5, 1.0, 0.0}, {0.0, 0.5, 1.0}, {1.0, 0.0, 0.5}};
}

/* {
  "責務": "test_cycle_has_uniform_nash_weight: 3すくみの Nash weight が 1/3 ずつになり、相性ベクトルが中心化されることを検証する",
  "処理": ["1: 評価する", "2: 各 Nash weight が 1/3 であることを確認する", "3: matchup_vector が勝率の中心化値であることを確認する"]
} */
void test_cycle_has_uniform_nash_weight() {
    const auto result = kadoka::league::evaluate_nash_averaging({1500.0, 1500.0, 1500.0}, make_rock_paper_scissors());
    double total = 0.0;
    for (const double weight : result.nash_weight) {
        expect(near(weight, 1.0 / 3.0, 1e-9), "3すくみの Nash weight は 1/3 であるべきです");
        total += weight;
    }
    expect(near(total, 1.0), "Nash weight の総和は 1 であるべきです");
    expect(near(result.matchup_vector[0][1], 0.5) && near(result.matchup_vector[0][2], -0.5),
           "matchup_vector は勝率 - 0.5 に一致すべきです");
    expect(near(result.matchup_vector[1][0], -0.5), "matchup_vector は反対称であるべきです");
}

/* {
  "責務": "test_population_contribution_of_cycle: 3すくみから1個体を除くと、残りの2個体の Nash が受ける最大得点 0.5 だけ増えることを検証する",
  "処理": ["1: 評価する", "2: 各 population contribution が 0.5 であることを確認する"]
} */
void test_population_contribution_of_cycle() {
    const auto result = kadoka::league::evaluate_nash_averaging({1500.0, 1500.0, 1500.0}, make_rock_paper_scissors());
    for (const double contribution : result.population_contribution)
        expect(near(contribution, 0.5), "3すくみの population contribution は 0.5 であるべきです");
}

/* {
  "責務": "test_dominated_agent_has_zero_weight_and_contribution: 全員に負ける個体は Nash weight と population contribution が 0 になることを検証する",
  "処理": ["1: 3すくみに全員へ負ける個体 D を加える", "2: D の weight と contribution が 0 であることを確認する", "3: 3すくみの weight は 1/3 のままであることを確認する"]
} */
void test_dominated_agent_has_zero_weight_and_contribution() {
    std::vector<std::vector<double>> win_rate = {
        {0.5, 1.0, 0.0, 1.0},
        {0.0, 0.5, 1.0, 1.0},
        {1.0, 0.0, 0.5, 1.0},
        {0.0, 0.0, 0.0, 0.5},
    };
    const auto result = kadoka::league::evaluate_nash_averaging({1500.0, 1500.0, 1500.0, 1200.0}, win_rate);
    expect(near(result.nash_weight[3], 0.0), "全員に負ける個体の Nash weight は 0 であるべきです");
    expect(near(result.population_contribution[3], 0.0), "Nash weight 0 の個体の contribution は 0 であるべきです");
    for (std::size_t i = 0; i < 3; ++i)
        expect(near(result.nash_weight[i], 1.0 / 3.0), "3すくみの Nash weight は 1/3 であるべきです");
}

/* {
  "責務": "test_nash_conditions_hold_for_asymmetric_pool: 非自明な勝率行列で Nash 条件（どの個体にも負けない）と総和 1 を検証する",
  "処理": ["1: 5個体の勝率行列を与える", "2: 各個体 k について Σ_j weight_j * A[k][j] <= 1e-9 を確認する", "3: weight が非負で総和 1 であることを確認する"]
} */
void test_nash_conditions_hold_for_asymmetric_pool() {
    const std::vector<std::vector<double>> win_rate = {
        {0.5, 0.7, 0.4, 0.6, 0.9}, {0.3, 0.5, 0.8, 0.2, 0.5}, {0.6, 0.2, 0.5, 0.7, 0.1},
        {0.4, 0.8, 0.3, 0.5, 0.6}, {0.1, 0.5, 0.9, 0.4, 0.5},
    };
    const std::vector<double> rating(5, 1500.0);
    const auto result = kadoka::league::evaluate_nash_averaging(rating, win_rate);
    double total = 0.0;
    for (const double weight : result.nash_weight) {
        expect(weight >= 0.0, "Nash weight は非負であるべきです");
        total += weight;
    }
    expect(near(total, 1.0), "Nash weight の総和は 1 であるべきです");
    for (std::size_t k = 0; k < 5; ++k) {
        double score = 0.0;
        for (std::size_t j = 0; j < 5; ++j)
            score += result.nash_weight[j] * result.matchup_vector[k][j];
        expect(score <= 1e-9, "Nash 混合戦略はどの個体にも負け越さないべきです");
    }
}

/* {
  "責務": "test_four_values_are_stored_separately: individual rating を変えずに保持し、他の3値と混ぜないことを検証する",
  "処理": ["1: 3すくみに rating を与える", "2: individual_rating が入力と一致することを確認する", "3: 各値の大きさが個体数と一致することを確認する"]
} */
void test_four_values_are_stored_separately() {
    const std::vector<double> rating = {1612.5, 1500.0, 1387.5};
    const auto result = kadoka::league::evaluate_nash_averaging(rating, make_rock_paper_scissors());
    expect(result.individual_rating == rating, "individual_rating は入力の値を変えずに保持すべきです");
    expect(result.matchup_vector.size() == 3 && result.nash_weight.size() == 3 &&
               result.population_contribution.size() == 3,
           "4つの値は個体数と同じ大きさであるべきです");
}

/* {
  "責務": "test_invalid_inputs_are_rejected: 不正な入力（個体数不足・大きさ不一致・対称性違反・範囲外）を std::invalid_argument で拒否することを検証する",
  "処理": ["1: 1個体の入力を拒否する", "2: rating と勝率の大きさ不一致を拒否する", "3: 対称性違反を拒否する", "4: 自己対局の勝率が 0.5 でないものを拒否する", "5: 範囲外の勝率を拒否する"]
} */
void test_invalid_inputs_are_rejected() {
    bool rejected = false;
    try {
        static_cast<void>(kadoka::league::evaluate_nash_averaging({1500.0}, {{0.5}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "1個体の入力は拒否すべきです");

    rejected = false;
    try {
        static_cast<void>(kadoka::league::evaluate_nash_averaging({1500.0, 1500.0}, make_rock_paper_scissors()));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "rating と勝率の個体数の不一致は拒否すべきです");

    /* 対称な2個体の入力は例外にならないべき（例外が出ればテスト失敗） */
    const auto pair = kadoka::league::evaluate_nash_averaging({1.0, 1.0}, {{0.5, 0.7}, {0.3, 0.5}});
    expect(near(pair.nash_weight[0] + pair.nash_weight[1], 1.0), "対称な2個体の Nash weight は総和 1 であるべきです");

    rejected = false;
    try {
        static_cast<void>(kadoka::league::evaluate_nash_averaging({1.0, 1.0}, {{0.5, 0.7}, {0.6, 0.5}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "勝率の対称性違反は拒否すべきです");

    rejected = false;
    try {
        static_cast<void>(kadoka::league::evaluate_nash_averaging({1.0, 1.0}, {{0.4, 0.6}, {0.4, 0.6}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "自己対局の勝率が 0.5 でない入力は拒否すべきです");

    rejected = false;
    try {
        static_cast<void>(kadoka::league::evaluate_nash_averaging({1.0, 1.0}, {{0.5, 1.5}, {-0.5, 0.5}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "範囲外の勝率は拒否すべきです");
}

} // namespace

int main() {
    try {
        test_cycle_has_uniform_nash_weight();
        test_population_contribution_of_cycle();
        test_dominated_agent_has_zero_weight_and_contribution();
        test_nash_conditions_hold_for_asymmetric_pool();
        test_four_values_are_stored_separately();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "nash averaging test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "nash averaging tests passed\n";
    return 0;
}
