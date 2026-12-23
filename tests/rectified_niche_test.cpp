#include "kadoka/niche/rectified_niche.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace niche = kadoka::niche;

// 実行した検証の件数。成功した検査だけを数える。
int g_checks = 0;

/*
{
  "責務": {
    "check": "1件の検証結果を数え、失敗時は理由付きで例外にする"
  },
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時に出す説明"
  },
  "エラー": {
    "std::runtime_error": "条件が偽のとき"
  }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("検証に失敗しました: " + message);
    }
    ++g_checks;
}

/*
{
  "責務": {
    "near": "2つの実数が許容誤差内で一致するかを判定する"
  },
  "引数": {
    "left": "比較する値",
    "right": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "bool": "差が許容誤差以内なら true"
  }
}
*/
bool near(double left, double right, double tolerance = 1e-9) {
    return std::abs(left - right) <= tolerance;
}

/*
{
  "責務": {
    "rock_paper_scissors": "3すくみの利得行列を返す（循環の基本形）"
  },
  "戻り値": {
    "niche::PayoffMatrix": "グー・チョキ・パーの反対称の利得行列"
  }
}
*/
niche::PayoffMatrix rock_paper_scissors() {
    return {{0.0, -1.0, 1.0}, {1.0, 0.0, -1.0}, {-1.0, 1.0, 0.0}};
}

/*
{
  "責務": {
    "transitive_game": "0 が全てに勝ち、i が j より大きい番号に勝つ推移的な4戦略の利得行列を返す"
  },
  "戻り値": {
    "niche::PayoffMatrix": "推移的な反対称の利得行列"
  }
}
*/
niche::PayoffMatrix transitive_game() {
    niche::PayoffMatrix payoff(4, std::vector<double>(4, 0.0));
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t j = i + 1; j < 4; ++j) {
            payoff[i][j] = 1.0;
            payoff[j][i] = -1.0;
        }
    }
    return payoff;
}

/*
{
  "責務": {
    "test_nash_rock_paper_scissors": "3すくみの均衡が一様分布で、exploitability が 0 になることを検証する"
  }
}
*/
void test_nash_rock_paper_scissors() {
    const niche::NashResult result = niche::solve_symmetric_nash(rock_paper_scissors());
    for (double value : result.strategy) {
        check(near(value, 1.0 / 3.0), "3すくみの均衡は一様分布");
    }
    check(near(result.exploitability, 0.0), "3すくみの exploitability は 0");
}

/*
{
  "責務": {
    "test_nash_transitive": "推移的なゲームでは最強の戦略だけが純粋戦略の均衡になることを検証する"
  }
}
*/
void test_nash_transitive() {
    const niche::NashResult result = niche::solve_symmetric_nash(transitive_game());
    check(near(result.strategy[0], 1.0), "推移的な利得の均衡は最強の戦略 0 の純粋戦略");
    for (std::size_t j = 1; j < 4; ++j) {
        check(near(result.strategy[j], 0.0), "最強以外の戦略の確率は 0");
    }
    check(near(result.exploitability, 0.0), "推移的な利得の exploitability は 0");
}

/*
{
  "責務": {
    "test_nash_general_property": "非対称な利得の行列でも、混合戦略が確率分布で exploitability が小さいことを検証する"
  }
}
*/
void test_nash_general_property() {
    const niche::PayoffMatrix payoff = {
        {0.0, 0.5, -0.8, 0.2},
        {-0.5, 0.0, 0.6, -0.1},
        {0.8, -0.6, 0.0, 0.3},
        {-0.2, 0.1, -0.3, 0.0},
    };
    const niche::NashResult result = niche::solve_symmetric_nash(payoff);
    double total = 0.0;
    for (double value : result.strategy) {
        check(value >= 0.0, "混合戦略は非負");
        total += value;
    }
    check(near(total, 1.0), "混合戦略の合計は 1");
    check(result.exploitability <= 1e-9, "均衡の exploitability は 1e-9 以下");
}

/*
{
  "責務": {
    "test_invalid_payoff": "正方でない、非反対称、範囲外、非有限の利得行列を拒否することを検証する"
  }
}
*/
void test_invalid_payoff() {
    auto rejects = [](const niche::PayoffMatrix& payoff) {
        try {
            niche::validate_payoff_matrix(payoff);
            return false;
        } catch (const std::invalid_argument&) {
            return true;
        }
    };
    check(rejects({}), "空の行列は拒否");
    check(rejects({{0.0, 1.0}}), "非正方は拒否");
    check(rejects({{0.0, 0.5}, {0.4, 0.0}}), "非反対称は拒否");
    check(rejects({{0.0, 1.5}, {-1.5, 0.0}}), "範囲外は拒否");
    check(rejects({{0.0, std::nan("")}, {0.0, 0.0}}), "NaN は拒否");
    check(rejects({{0.1, 0.0}, {0.0, 0.0}}), "対角が 0 でない行列は拒否");
    check(!rejects(rock_paper_scissors()), "正しい行列は受理");
}

/*
{
  "責務": {
    "test_cycle_detection": "3すくみを循環として検出し、推移的な利得では循環が無いことを検証する"
  }
}
*/
void test_cycle_detection() {
    const niche::CycleReport cyclic = niche::detect_cycles(rock_paper_scissors());
    check(cyclic.has_non_transitive_cycle, "3すくみは循環");
    check(cyclic.cyclic_groups.size() == 1, "3すくみの成分は1つ");
    check((cyclic.cyclic_groups[0] == std::vector<std::size_t>{0, 1, 2}), "3すくみの成分は 0,1,2");

    const niche::CycleReport transitive = niche::detect_cycles(transitive_game());
    check(!transitive.has_non_transitive_cycle, "推移的な利得は循環なし");
    check(transitive.cyclic_groups.empty(), "推移的な利得は成分なし");
}

/*
{
  "責務": {
    "test_cycle_with_dominated_member": "循環の成分に含まれない戦略を、循環から外して報告することを検証する"
  }
}
*/
void test_cycle_with_dominated_member() {
    // 0→1→2→0 の循環と、3 は全てに勝つが循環には入らない戦略。
    const niche::PayoffMatrix payoff = {
        {0.0, 1.0, -1.0, -1.0},
        {-1.0, 0.0, 1.0, -1.0},
        {1.0, -1.0, 0.0, -1.0},
        {1.0, 1.0, 1.0, 0.0},
    };
    const niche::CycleReport report = niche::detect_cycles(payoff);
    check(report.cyclic_groups.size() == 1, "循環成分は1つ");
    check((report.cyclic_groups[0] == std::vector<std::size_t>{0, 1, 2}), "循環に 3 は含まれない");

    bool rejected_margin = false;
    try {
        niche::detect_cycles(payoff, -0.1);
    } catch (const std::invalid_argument&) {
        rejected_margin = true;
    }
    check(rejected_margin, "負の margin は拒否");
}

/*
{
  "責務": {
    "test_rectified_weights": "対象を負かす Nash 支持だけを残して正規化し、負かす者が無いときは nullopt を返すことを検証する"
  }
}
*/
void test_rectified_weights() {
    const std::vector<double> uniform = {1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0};
    // 戦略 0 を負かすのは 1 だけ（A[1][0] = 1）。
    const auto weights = niche::rectified_niche_weights(uniform, rock_paper_scissors(), 0);
    check(weights.has_value(), "3すくみでは対象 0 のニッチが作れる");
    check(near((*weights)[0], 0.0) && near((*weights)[1], 1.0) && near((*weights)[2], 0.0),
          "対象 0 を負かすのは 1 だけなので分布は e_1");

    // 推移的な利得で最強の戦略 0 は誰にも負けないので、ニッチは作れない。
    const std::vector<double> pure = {1.0, 0.0, 0.0, 0.0};
    check(!niche::rectified_niche_weights(pure, transitive_game(), 0).has_value(), "最強の戦略のニッチは無い");

    bool rejected_sum = false;
    try {
        niche::rectified_niche_weights({0.5, 0.2, 0.2}, rock_paper_scissors(), 0);
    } catch (const std::invalid_argument&) {
        rejected_sum = true;
    }
    check(rejected_sum, "合計が 1 でない nash は拒否");
}

/*
{
  "責務": {
    "test_niche_champion": "期待利得が最大の候補を選び、同点なら index が小さい候補を選ぶことを検証する"
  }
}
*/
void test_niche_champion() {
    // 候補 0 はグー、候補 1 はチョキ、候補 2 はパーを模した利得（population は 0,1,2 の順）。
    const niche::PayoffMatrix candidates = {
        {0.0, -1.0, 1.0},
        {1.0, 0.0, -1.0},
        {-1.0, 1.0, 0.0},
    };
    const niche::NicheChampion champion = niche::select_niche_champion(0, {0.0, 1.0, 0.0}, candidates);
    check(champion.candidate == 2 && near(champion.expected_payoff, 1.0), "分布 e_1 に最も強い候補は 2");
    check(champion.niche_target == 0, "ニッチの対象を写す");

    const niche::NicheChampion tie =
        niche::select_niche_champion(1, {0.5, 0.5, 0.0}, {{1.0, 1.0, 0.0}, {1.0, 1.0, 0.0}});
    check(tie.candidate == 0 && near(tie.expected_payoff, 1.0), "同点は index が小さい候補");
}

/*
{
  "責務": {
    "test_hall_of_fame": "殿堂へ重複なく追加し、既存の順序を保つことを検証する"
  }
}
*/
void test_hall_of_fame() {
    const std::vector<std::size_t> hall = niche::add_to_hall_of_fame({3, 1}, {1, 4, 4, 0});
    check((hall == std::vector<std::size_t>{3, 1, 4, 0}), "既存の順序を保ち、重複は追加しない");
}

} // namespace

int main() {
    try {
        test_nash_rock_paper_scissors();
        test_nash_transitive();
        test_nash_general_property();
        test_invalid_payoff();
        test_cycle_detection();
        test_cycle_with_dominated_member();
        test_rectified_weights();
        test_niche_champion();
        test_hall_of_fame();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::printf("rectified_niche_test: %d checks passed\n", g_checks);
    return 0;
}
