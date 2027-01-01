#include "kadoka/student_of_games/sog_components.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::student_of_games::has_equal_budget;
using kadoka::student_of_games::RegretMatcher;
using kadoka::student_of_games::ResultSelector;
using kadoka::student_of_games::update_belief;

/* {
  "責務": { "require": "Release でも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待する条件", "message": "失敗時の理由" },
  "エラー": { "runtime_error": "条件が偽のとき" }
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "expect_throw": "関数が指定の例外を送出することを確かめる" },
  "処理": ["関数を実行する", "invalid_argument が出なければ失敗にする"],
  "引数": { "action": "実行する処理", "message": "失敗時の理由" },
  "エラー": { "runtime_error": "例外が出なかったとき" }
} */
template <typename Action> void expect_invalid_argument(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": { "test_regret_matching_basics": "レグレットと戦略の初期値、正の後悔への比例を検証する" },
  "処理": ["一様な初期戦略を確かめる", "効用が1つだけ高い時に、その行動へ寄ることを確かめる"]
} */
void test_regret_matching_basics() {
    RegretMatcher matcher(3);
    const std::vector<double> initial = matcher.current_strategy();
    for (double p : initial) {
        require(std::abs(p - 1.0 / 3.0) < 1e-12, "初期戦略は一様である必要があります");
    }
    const std::array<double, 3> utilities{1.0, 0.0, 0.0};
    matcher.accumulate(utilities);
    /* 期待値は一様戦略で 1/3、後悔は行動0が 2/3、他が -1/3 になり、正の後悔だけが残る */
    const std::vector<double> next = matcher.current_strategy();
    require(std::abs(next[0] - 1.0) < 1e-12, "正の後悔を持つ行動だけが選ばれる必要があります");
    require(next[1] == 0.0 && next[2] == 0.0, "負の後悔の行動は選ばれない必要があります");
    require(matcher.iterations() == 1, "累積回数が1である必要があります");
}

/* {
  "責務": { "test_regret_matching_converges_on_rock_paper_scissors": "じゃんけんの自己対戦で平均戦略が一様分布に近づくことを検証する" },
  "処理": ["2人が互いの平均戦略に対する効用で更新する", "反復後の平均戦略が各1/3に近いことを確かめる"]
} */
void test_regret_matching_converges_on_rock_paper_scissors() {
    /* 行は自分の手、列は相手の手（グー、チョキ、パー）の利得 */
    const std::array<std::array<double, 3>, 3> payoff{{
        {0.0, 1.0, -1.0},
        {-1.0, 0.0, 1.0},
        {1.0, -1.0, 0.0},
    }};
    RegretMatcher first(3);
    RegretMatcher second(3);
    for (int iteration = 0; iteration < 20000; ++iteration) {
        const std::vector<double> p1 = first.current_strategy();
        const std::vector<double> p2 = second.current_strategy();
        std::array<double, 3> u1{};
        std::array<double, 3> u2{};
        for (std::size_t a = 0; a < 3; ++a) {
            for (std::size_t b = 0; b < 3; ++b) {
                u1[a] += payoff[a][b] * p2[b];
                u2[b] -= payoff[a][b] * p1[a];
            }
        }
        first.accumulate(u1);
        second.accumulate(u2);
    }
    const std::vector<double> average = first.average_strategy();
    for (double p : average) {
        require(std::abs(p - 1.0 / 3.0) < 0.02, "平均戦略はじゃんけんの均衡（各1/3）に近い必要があります");
    }
}

/* {
  "責務": { "test_regret_matcher_rejects_invalid_input": "行動数0、長さ違い、非有限の効用・重みを拒否し、状態を変えないことを検証する" },
  "処理": ["不正な入力で例外を確かめる", "拒否後も反復回数が変わらないことを確かめる"]
} */
void test_regret_matcher_rejects_invalid_input() {
    expect_invalid_argument([] { RegretMatcher(0); }, "行動数0は拒否する必要があります");
    RegretMatcher matcher(2);
    const std::array<double, 3> wrong_size{1.0, 0.0, 0.0};
    expect_invalid_argument([&] { matcher.accumulate(wrong_size); }, "長さ違いは拒否する必要があります");
    const std::array<double, 2> not_finite{1.0, std::nan("")};
    expect_invalid_argument([&] { matcher.accumulate(not_finite); }, "非有限の効用は拒否する必要があります");
    const std::array<double, 2> valid{1.0, 0.0};
    expect_invalid_argument([&] { matcher.accumulate(valid, -1.0); }, "負の重みは拒否する必要があります");
    require(matcher.iterations() == 0, "拒否された更新で状態が変わってはいけません");
}

/* {
  "責務": { "test_belief_update": "尤度による事後の更新、正規化、矛盾した観測の拒否を検証する" },
  "処理": ["尤度に比例した事後を確かめる", "全状態で0の尤度を拒否することを確かめる"]
} */
void test_belief_update() {
    const std::array<double, 2> prior{0.5, 0.5};
    const std::array<double, 2> likelihood{0.9, 0.1};
    const std::vector<double> posterior = update_belief(prior, likelihood);
    require(std::abs(posterior[0] - 0.9) < 1e-12 && std::abs(posterior[1] - 0.1) < 1e-12,
            "事後は尤度に比例して正規化される必要があります");
    const std::array<double, 2> zero{0.0, 0.0};
    expect_invalid_argument([&] { static_cast<void>(update_belief(prior, zero)); },
                            "全状態で0の尤度は拒否する必要があります");
    const std::array<double, 1> short_likelihood{1.0};
    expect_invalid_argument([&] { static_cast<void>(update_belief(prior, short_likelihood)); },
                            "長さ違いは拒否する必要があります");
}

/* {
  "責務": { "test_result_selector_learns_from_results": "対局結果の経験から勝率の高い候補へ選択が移ることを検証する" },
  "処理": ["未対局の候補を先に選ぶことを確かめる", "結果を記録して良い候補へ選択が集まることを確かめる"]
} */
void test_result_selector_learns_from_results() {
    ResultSelector selector(2, 1.0);
    require(selector.select() == 0, "未対局の候補は添字の小さい順に選ばれる必要があります");
    /* 候補1は必ず勝ち、候補0は必ず負けとして結果を記録する */
    std::size_t chosen_one = 0;
    for (int round = 0; round < 200; ++round) {
        const std::size_t arm = selector.select();
        selector.record(arm, arm == 1 ? 1.0 : 0.0);
        if (arm == 1) {
            ++chosen_one;
        }
    }
    require(chosen_one > 150, "勝率の高い候補へ対局が集まる必要があります");
    require(selector.games(0) + selector.games(1) == 200, "対局数の合計が一致する必要があります");
    require(std::abs(selector.mean(1) - 1.0) < 1e-12, "平均結果は記録と一致する必要があります");
}

/* {
  "責務": { "test_result_selector_rejects_invalid_input": "候補数0、係数の不正、範囲外の添字、範囲外の結果を拒否することを検証する" },
  "処理": ["不正な構築と記録で例外を確かめる", "拒否後も対局数が変わらないことを確かめる"]
} */
void test_result_selector_rejects_invalid_input() {
    expect_invalid_argument([] { ResultSelector(0, 1.0); }, "候補数0は拒否する必要があります");
    expect_invalid_argument([] { ResultSelector(2, -0.5); }, "負の係数は拒否する必要があります");
    ResultSelector selector(2, 1.0);
    bool out_of_range = false;
    try {
        selector.record(2, 0.5);
    } catch (const std::out_of_range&) {
        out_of_range = true;
    }
    require(out_of_range, "範囲外の添字は out_of_range で拒否する必要があります");
    expect_invalid_argument([&] { selector.record(0, 1.5); }, "1を超える結果は拒否する必要があります");
    require(selector.games(0) == 0, "拒否された記録で対局数が変わってはいけません");
}

/* {
  "責務": { "test_equal_budget_check": "同一予算の検査が、揃っている時だけ真を返すことを検証する" },
  "処理": ["全て同じ値で真を確かめる", "1つでも違う時と空の時に偽を確かめる"]
} */
void test_equal_budget_check() {
    const std::array<std::uint64_t, 3> equal{100, 100, 100};
    const std::array<std::uint64_t, 2> unequal{100, 99};
    const std::array<std::uint64_t, 0> empty{};
    require(has_equal_budget(equal), "全候補の予算が同じなら真である必要があります");
    require(!has_equal_budget(unequal), "予算が違えば偽である必要があります");
    require(!has_equal_budget(std::span<const std::uint64_t>(empty)), "空の予算は偽である必要があります");
}

} /* namespace */

int main() {
    try {
        test_regret_matching_basics();
        test_regret_matching_converges_on_rock_paper_scissors();
        test_regret_matcher_rejects_invalid_input();
        test_belief_update();
        test_result_selector_learns_from_results();
        test_result_selector_rejects_invalid_input();
        test_equal_budget_check();
    } catch (const std::exception& error) {
        std::cerr << "student_of_games test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "student_of_games test passed\n";
    return 0;
}
