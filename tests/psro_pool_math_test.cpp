#include "kadoka/psro/pool_math.hpp"

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

namespace psro = kadoka::psro;

// 実行した検証の件数。成功した検査だけを数える。
int g_checks = 0;

/*
{
  "責務": {
    "check": "1件の検証結果を数え、失敗時は理由付きで例外にする"
  },
  "引数": {
    "condition": "成立を期待する条件",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "条件が偽のとき"
  }
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        throw std::runtime_error(label);
    }
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で一致するかを判定する"
  },
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容差"
  },
  "戻り値": "差の絶対値が許容差以下なら true"
}
*/
bool near(double a, double b, double tolerance) {
    return std::abs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_invalid": "処理が invalid_argument を送出することを検証する"
  },
  "引数": {
    "action": "検証する処理",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "例外が送出されなかった、または別の例外だったとき"
  }
}
*/
void expect_invalid(const std::function<void()>& action, const char* label) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, label);
}

// じゃんけんの得点行列（行の手が勝てば +1、負ければ -1）。
const psro::Matrix kRockPaperScissors = {
    {0.0, -1.0, 1.0},
    {1.0, 0.0, -1.0},
    {-1.0, 1.0, 0.0},
};

/*
{
  "責務": {
    "test_rock_paper_scissors": "じゃんけんの近似均衡が一様分布へ収束し、搾取可能性が小さいことを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_rock_paper_scissors() {
    const psro::NashApproximation result = psro::solve_zero_sum(kRockPaperScissors, 20000);
    check(result.iterations == 20000, "反復回数が記録される");
    check(result.exploitability < 0.02, "じゃんけんの搾取可能性が閾値未満");
    for (double p : result.row) {
        check(near(p, 1.0 / 3.0, 0.02), "じゃんけんの行側は一様に近い");
    }
    for (double q : result.col) {
        check(near(q, 1.0 / 3.0, 0.02), "じゃんけんの列側は一様に近い");
    }
    check(near(result.value, 0.0, 0.02), "じゃんけんの値は0に近い");
}

/*
{
  "責務": {
    "test_matching_pennies": "マッチングペニーの近似均衡が搾取されにくいことを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_matching_pennies() {
    const psro::Matrix pennies = {{1.0, -1.0}, {-1.0, 1.0}};
    const psro::NashApproximation result = psro::solve_zero_sum(pennies, 20000);
    check(result.exploitability < 0.02, "マッチングペニーの搾取可能性が閾値未満");
    check(near(result.row[0], 0.5, 0.02), "マッチングペニーの行側は1/2に近い");
}

/*
{
  "責務": {
    "test_dominant_strategy": "支配戦略がある行列で純粋な均衡へ収束することを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_dominant_strategy() {
    // 行0は行1を支配し、列1は列0を支配する（列側は得点を小さくしたい）。
    const psro::Matrix game = {{2.0, 1.0}, {1.0, 0.0}};
    const psro::NashApproximation result = psro::solve_zero_sum(game, 5000);
    check(result.row[0] > 0.98, "支配戦略の行を選ぶ確率が高い");
    check(result.col[1] > 0.98, "支配戦略の列を選ぶ確率が高い");
    check(near(result.value, 1.0, 0.02), "支配戦略の行列の値は1に近い");
    check(result.exploitability < 0.02, "支配戦略の行列の搾取可能性が閾値未満");
}

/*
{
  "責務": {
    "test_exploitability_formula": "搾取可能性の式が均衡と非均衡の両方で既知の値と一致することを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_exploitability_formula() {
    const std::vector<double> uniform = {1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0};
    check(near(psro::exploitability(kRockPaperScissors, uniform, uniform), 0.0, 1e-12),
          "じゃんけんの一様な組は搾取可能性0");
    check(near(psro::best_response_value(kRockPaperScissors, uniform), 0.0, 1e-12),
          "一様な相手に対する最良応答の得点は0");

    // 行側がグーのみ、列側がグーのみ。行側の最良応答はパーで+1、列側の最良応答はパーで-1を得る。
    const std::vector<double> rock = {1.0, 0.0, 0.0};
    check(near(psro::exploitability(kRockPaperScissors, rock, rock), 2.0, 1e-12), "純粋な組の搾取可能性は2");
    check(near(psro::best_response_value(kRockPaperScissors, rock), 1.0, 1e-12),
          "グーに対する最良応答の得点は1（パー）");
}

/*
{
  "責務": {
    "test_candidate_acceptance": "候補の利得判定が厳密な閾値比較で行われることを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_candidate_acceptance() {
    const std::vector<double> candidate = {1.0, 0.0};
    const std::vector<double> mix = {0.5, 0.5};
    // 期待得点は0.5。現在の均衡値0.2なら利得は0.3。
    check(psro::accepts_candidate(candidate, mix, 0.2, 0.2), "利得0.3は閾値0.2を超える");
    check(!psro::accepts_candidate(candidate, mix, 0.2, 0.4), "利得0.3は閾値0.4を超えない");
    check(!psro::accepts_candidate(candidate, mix, 0.5, 0.0), "利得0は閾値0を厳密に超えない");
}

/*
{
  "責務": {
    "test_duplicate_detection": "得点ベクトルの重複判定が許容差を境界として働くことを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_duplicate_detection() {
    const std::vector<double> a = {1.0, -1.0, 0.0};
    const std::vector<double> near_a = {1.0 + 1e-9, -1.0, 0.0};
    const std::vector<double> far_a = {1.0 + 1e-3, -1.0, 0.0};
    check(psro::is_duplicate_member(a, near_a, 1e-6), "許容差内の差は重複とみなす");
    check(!psro::is_duplicate_member(a, far_a, 1e-6), "許容差を超える差は重複とみなさない");
    check(psro::is_duplicate_member(a, a, 0.0), "同一ベクトルは許容差0でも重複");
}

/*
{
  "責務": {
    "test_pool_addition": "プール追加が利得と重複の両方を満たす候補だけを受け入れることを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_pool_addition() {
    const psro::Matrix pool = {{0.0, 1.0}};
    const std::vector<double> mix = {0.5, 0.5};
    const std::vector<double> novel = {1.0, 0.0};
    const std::vector<double> duplicate = {0.0, 1.0};
    // 既存メンバーと同一の候補は利得があっても追加しない。
    check(psro::can_add_to_pool(pool, novel, mix, 0.2, 0.2, 1e-6), "新しく利得の大きい候補は追加する");
    check(!psro::can_add_to_pool(pool, duplicate, mix, 0.2, 0.2, 1e-6), "既存メンバーと重複する候補は追加しない");
    check(!psro::can_add_to_pool(pool, novel, mix, 0.2, 0.4, 1e-6), "利得不足の候補は追加しない");
}

/*
{
  "責務": {
    "test_invalid_inputs": "不正な行列・戦略・引数を invalid_argument で拒否することを検証する"
  },
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_invalid_inputs() {
    const std::vector<double> one = {1.0, 0.0, 0.0};
    const std::vector<double> two = {1.0, 0.0};
    const std::vector<double> uniform = {1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0};
    const std::vector<double> sum_too_big = {0.5, 0.5, 0.5};
    const std::vector<double> short_mix = {0.5, 0.5};
    const std::vector<double> negative = {-0.5, 1.0, 0.5};
    expect_invalid([] { psro::solve_zero_sum({}, 10); }, "空の行列を拒否する");
    expect_invalid([] { psro::solve_zero_sum({{1.0, 2.0}, {1.0}}, 10); }, "矩形でない行列を拒否する");
    expect_invalid([] { psro::solve_zero_sum({{std::numeric_limits<double>::quiet_NaN()}}, 10); },
                   "NaNの得点を拒否する");
    expect_invalid([] { psro::solve_zero_sum(kRockPaperScissors, 0); }, "反復回数0を拒否する");
    expect_invalid([&] { psro::exploitability(kRockPaperScissors, sum_too_big, uniform); },
                   "総和が1でない戦略を拒否する");
    expect_invalid([&] { psro::exploitability(kRockPaperScissors, short_mix, uniform); }, "長さの不一致を拒否する");
    expect_invalid([&] { psro::best_response_value(kRockPaperScissors, negative); }, "負の確率を拒否する");
    expect_invalid([&] { psro::is_duplicate_member(one, two, 0.0); }, "比較ベクトルの長さ不一致を拒否する");
    expect_invalid([&] { psro::is_duplicate_member(one, one, -1.0); }, "負の許容差を拒否する");
    expect_invalid([&] { psro::accepts_candidate(one, short_mix, 0.0, 0.0); }, "利得判定で長さ不一致を拒否する");
}

} // namespace

int main() {
    try {
        test_rock_paper_scissors();
        test_matching_pennies();
        test_dominant_strategy();
        test_exploitability_formula();
        test_candidate_acceptance();
        test_duplicate_detection();
        test_pool_addition();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "psro_pool_math_test failed: %s\n", error.what());
        return 1;
    }
    std::printf("psro_pool_math_test: %d checks passed\n", g_checks);
    return 0;
}
