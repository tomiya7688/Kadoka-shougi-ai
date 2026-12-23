#include "kadoka/test_time/test_time_budget.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 浮動小数の比較を許容誤差つきで行う],
//   処理: [1: 差の絶対値が許容誤差以下か確認する],
//   引数: [lhs: 比較対象] [rhs: 比較対象] [tolerance: 許容誤差],
//   戻り値: [一致とみなせれば true]
// }
bool near(const double lhs, const double rhs, const double tolerance = 1e-9) {
    return std::fabs(lhs - rhs) <= tolerance;
}

// {
//   責務: [expect_invalid_argument: 関数が invalid_argument を投げることを検証する],
//   処理: [1: 関数を呼び、invalid_argument が出ることを確認する],
//   引数: [action: 検証する処理],
//   戻り値: []
// }
template <typename Action> void expect_invalid_argument(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [main: 難しさ指標、重み、配分の上限と下限、合計予算を検査する],
//   処理: [
//     1: 指標から難しさを求める規則と中立値を確認する,
//     2: 難しさの重みの端点と不正入力を確認する,
//     3: 合計予算が上限と下限の範囲で配分されることを確認する,
//     4: 上限の合計が予算に届かない場合に使い切らないことを確認する,
//     5: 整数化の端数が合計を保つことを確認する,
//     6: 不正な入力と同じ入力での再現性を確認する
//   ],
//   引数: [],
//   戻り値: [成功時は 0]
// }
int main() {
    using namespace kadoka::test_time;

    // 難しさの指標: 候補差は 100 cp 基準、他は正規化値をそのまま使う
    check(near(estimate_difficulty({}), 0.5), "no indicators should give neutral difficulty");
    check(near(estimate_difficulty({.candidate_gap_cp = 100.0}), 0.5), "gap 100cp should give 0.5");
    check(near(estimate_difficulty({.candidate_gap_cp = 0.0}), 1.0), "gap 0 should be the hardest");
    check(near(estimate_difficulty({.candidate_gap_cp = 300.0}), 0.25), "gap 300cp should give 0.25");
    check(near(estimate_difficulty({.policy_entropy = 0.2}), 0.2), "entropy should pass through");
    check(
        near(estimate_difficulty({.candidate_gap_cp = 100.0, .policy_entropy = 0.9, .engine_disagreement = 0.1}), 0.5),
        "indicators should be averaged equally");

    expect_invalid_argument([] { (void)estimate_difficulty({.candidate_gap_cp = -1.0}); },
                            "negative gap should be rejected");
    expect_invalid_argument([] { (void)estimate_difficulty({.candidate_gap_cp = std::nan("")}); },
                            "NaN gap should be rejected");
    expect_invalid_argument([] { (void)estimate_difficulty({.policy_entropy = 1.5}); },
                            "entropy above 1 should be rejected");
    expect_invalid_argument([] { (void)estimate_difficulty({.engine_disagreement = -0.1}); },
                            "negative disagreement should be rejected");

    // 重み: 易しい端は easy_weight、難しい端は hard_weight を得る
    const BudgetPolicy policy{};
    check(near(difficulty_weight(0.0, policy), 0.5), "easy end should use easy_weight");
    check(near(difficulty_weight(1.0, policy), 1.5), "hard end should use hard_weight");
    check(near(difficulty_weight(0.5, policy), 1.0), "middle should interpolate");
    expect_invalid_argument([&] { (void)difficulty_weight(1.2, policy); }, "difficulty above 1 should be rejected");
    expect_invalid_argument([] { (void)difficulty_weight(0.5, BudgetPolicy{.min_units = 10, .max_units = 5}); },
                            "min above max should be rejected");

    // 難しい局面へ多く配分し、易しい局面へ少なく配分する（合計は予算と一致する）
    const BudgetAllocation split = allocate_budget({0.0, 1.0}, 1'000'000, policy);
    check(split.units.size() == 2, "allocation should keep input size");
    check(split.units[0] == 250'000 && split.units[1] == 750'000, "weights 0.5 and 1.5 should split 1:3");
    check(split.allocated_total == 1'000'000, "allocated total should equal the budget");

    // 下限は易しい局面を守り、合計は予算を超えない
    const BudgetPolicy floored{.min_units = 300'000, .max_units = 2'000'000};
    const BudgetAllocation lower = allocate_budget({0.0, 0.0, 1.0}, 1'000'000, floored);
    check(lower.allocated_total == 1'000'000, "lower bound case should use the whole budget");
    for (const std::uint64_t units : lower.units)
        check(units >= 300'000, "every position should keep at least min_units");

    // 上限の合計が予算に届かない場合は、上限で止めて使い切らない
    const BudgetAllocation capped = allocate_budget({0.0, 1.0, 1.0}, 10'000'000, policy);
    check(capped.allocated_total == 6'000'000, "budget above total max should be left unused");
    for (const std::uint64_t units : capped.units)
        check(units == 2'000'000, "every position should stop at max_units");

    // 3局面の等しい難しさで 100 を配る。整数化の端数が合計を保ち、各値は 33 か 34 になる
    const BudgetAllocation rounded =
        allocate_budget({0.5, 0.5, 0.5}, 100, BudgetPolicy{.min_units = 0, .max_units = 1000});
    check(rounded.allocated_total == 100, "rounding should keep the exact total");
    std::uint64_t rounded_sum = 0;
    for (const std::uint64_t units : rounded.units) {
        check(units == 33 || units == 34, "rounding should spread the remainder by at most one unit");
        rounded_sum += units;
    }
    check(rounded_sum == 100, "rounded units should sum to the budget");

    // 不正入力は拒否する
    expect_invalid_argument([] { (void)allocate_budget({}, 100, BudgetPolicy{}); }, "empty input should be rejected");
    expect_invalid_argument(
        [] {
            (void)allocate_budget({0.5, 0.5, 0.5}, 900'000, BudgetPolicy{.min_units = 400'000, .max_units = 2'000'000});
        },
        "sum of min_units above the budget should be rejected");
    expect_invalid_argument([] { (void)allocate_budget({1.5}, 100, BudgetPolicy{}); },
                            "difficulty above 1 should be rejected");
    expect_invalid_argument([] { (void)allocate_budget({0.5}, (std::uint64_t{1} << 53) + 1, BudgetPolicy{}); },
                            "budget above 2^53 should be rejected");

    // 同じ入力は同じ配分を返す
    const BudgetAllocation again = allocate_budget({0.0, 1.0}, 1'000'000, policy);
    check(again.units == split.units && again.allocated_total == split.allocated_total,
          "allocation should be reproducible");

    std::cout << "kadoka_test_time_budget_test: ok\n";
    return 0;
}
