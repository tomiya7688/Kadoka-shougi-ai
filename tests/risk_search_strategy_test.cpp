#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::risk_search::CvarStrategy;
using kadoka::risk_search::select_safest;
using kadoka::risk_search::WorstCaseStrategy;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較値] [rhs: 比較値],
//   戻り値: [same: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

// {
//   責務: [test_worst_case_is_minimum: 最悪ケースが最小値を返すことを確かめる],
//   処理: [1: 評価の列を渡す] [2: 最小値が返るか確かめる] [3: 空がnulloptになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_worst_case_is_minimum() {
    WorstCaseStrategy worst;
    const std::vector<double> replies{0.4, -0.3, 0.9};
    const auto value = worst.aggregate(replies);
    require(value.has_value() && near(*value, -0.3), "worst case must be the minimum");
    require(!worst.aggregate(std::span<const double>{}).has_value(), "empty replies must give nullopt");
    require(worst.name() == "worst_case", "worst case name");
}

// {
//   責務: [test_cvar_averages_worst_tail: CVaRが悪い側の割合の平均を返すことを確かめる],
//   処理: [1: 10件の評価で alpha=0.2（悪い2件）を使う] [2: 最悪2件の平均になるか確かめる] [3: alpha=1 が全体の平均になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cvar_averages_worst_tail() {
    const std::vector<double> replies{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    // 悪い側2件は 1 と 2。平均は 1.5。
    const auto tail = CvarStrategy(0.2).aggregate(replies);
    require(tail.has_value() && near(*tail, 1.5), "CVaR(0.2) must average the worst two replies");
    // alpha=1 は全体の平均 5.5。
    const auto whole = CvarStrategy(1.0).aggregate(replies);
    require(whole.has_value() && near(*whole, 5.5), "CVaR(1.0) must be the overall mean");
    // 件数が少なくても、最低1件は使う（0.01×3 を切り上げて1件）。
    const std::vector<double> three{0.5, 0.2, 0.9};
    const auto single = CvarStrategy(0.01).aggregate(three);
    require(single.has_value() && near(*single, 0.2), "CVaR must use at least one reply");
}

// {
//   責務: [test_cvar_bounds_worst_case: CVaRが最悪ケース以上で平均以下に収まることを確かめる],
//   処理: [1: 評価の列で3つの方式の値を比べる] [2: 最悪 ≤ CVaR ≤ 平均 になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cvar_bounds_worst_case() {
    const std::vector<double> replies{-1.0, 0.5, 2.0, 3.0, -0.2};
    const auto worst = WorstCaseStrategy().aggregate(replies);
    const auto cvar = CvarStrategy(0.4).aggregate(replies);
    const auto mean = CvarStrategy(1.0).aggregate(replies);
    require(worst.has_value() && cvar.has_value() && mean.has_value(), "all strategies must answer");
    require(*worst <= *cvar && *cvar <= *mean, "worst <= CVaR <= mean must hold");
}

// {
//   責務: [test_select_safest_prefers_robust_move: 平均が高くても応手が悪い手より、最悪の評価が良い手を選ぶことを確かめる],
//   処理: [1: 平均は高いが最悪が悪い手と、平均は低いが安定した手を用意する] [2: 最悪ケースでは安定した手が選ばれるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_select_safest_prefers_robust_move() {
    const std::vector<double> risky{3.0, 3.0, -5.0}; // 平均は高いが最悪は-5
    const std::vector<double> steady{0.5, 0.6, 0.4}; // 平均は低いが最悪は0.4
    const std::vector<std::span<const double>> moves{risky, steady};
    const auto chosen = select_safest(WorstCaseStrategy(), moves);
    require(chosen.has_value() && *chosen == 1, "worst case must prefer the robust move");

    const std::vector<double> empty;
    const std::vector<std::span<const double>> none{empty};
    require(!select_safest(WorstCaseStrategy(), none).has_value(), "moves without replies must give nullopt");
}

// {
//   責務: [test_invalid_inputs_rejected: 不正な alpha と非有限の評価を拒否することを確かめる],
//   処理: [1: alphaが0・負・1超・非有限の場合を試す] [2: 非有限の評価を試す] [3: いずれもinvalid_argumentになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出ない場合はruntime_error]
// }
void test_invalid_inputs_rejected() {
    const auto bad_alpha = [](double alpha) {
        try {
            (void)CvarStrategy(alpha);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(bad_alpha(0.0), "alpha 0 must be rejected");
    require(bad_alpha(-0.1), "negative alpha must be rejected");
    require(bad_alpha(1.5), "alpha above 1 must be rejected");
    require(bad_alpha(std::numeric_limits<double>::infinity()), "infinite alpha must be rejected");

    const std::vector<double> poisoned{0.1, std::numeric_limits<double>::quiet_NaN()};
    bool thrown = false;
    try {
        (void)WorstCaseStrategy().aggregate(poisoned);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "NaN reply must be rejected");
}

} // namespace

int main() {
    try {
        test_worst_case_is_minimum();
        test_cvar_averages_worst_tail();
        test_cvar_bounds_worst_case();
        test_select_safest_prefers_robust_move();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "risk_search_strategy_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
