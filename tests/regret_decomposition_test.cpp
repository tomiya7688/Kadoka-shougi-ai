#include "kadoka/regret_decomposition/regret_decomposition.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::regret_decomposition::compute_shares;
using kadoka::regret_decomposition::DecompositionConfig;
using kadoka::regret_decomposition::FactorContribution;
using kadoka::regret_decomposition::FactorShare;
using kadoka::regret_decomposition::total_loss_of_move;
using kadoka::regret_decomposition::validate_decomposition;

/* {
  "責務": "条件が偽なら失敗として終了する",
  "処理": [
    "条件を確認する",
    "偽なら標準エラーへ出して終了する"
  ],
  "引数": {
    "condition": "確認する条件",
    "message": "失敗時の説明"
  },
  "戻り値": {},
  "副作用": [
    "偽なら終了する"
  ],
  "エラー": []
} */
void expect(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

/* {
  "責務": "二つの実数がほぼ等しいか確認する",
  "処理": [
    "差の絶対値が許容誤差以下か比べる"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "same": "一致とみなせるならtrue"
  },
  "副作用": [],
  "エラー": []
} */
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::abs(a - b) <= tolerance;
}

/* {
  "責務": "例外が投げられることを確認する",
  "処理": [
    "関数を実行し、std::invalid_argument が投げられれば成功とする"
  ],
  "引数": {
    "action": "実行する処理"
  },
  "戻り値": {
    "thrown": "invalid_argument が投げられたならtrue"
  },
  "副作用": [],
  "エラー": []
} */
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": "寄与の合計が損失と一致し、割合が非負で合計1になることを確認する",
  "処理": [
    "三つの要因（読み抜け・危険の見落とし・評価の誤り）で分解する",
    "割合が入力と同じ順序で、非負かつ合計1になるか確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": []
} */
void test_shares_sum_to_one() {
    const std::vector<FactorContribution> contributions{
        {"読み抜け", 120.0},
        {"危険の見落とし", 60.0},
        {"評価の誤り", 20.0},
    };
    const double total = 200.0;
    validate_decomposition(total, contributions, DecompositionConfig{});
    const std::vector<FactorShare> shares = compute_shares(total, contributions, DecompositionConfig{});
    expect(shares.size() == 3, "share count must match contributions");
    expect(shares[0].factor == "読み抜け" && shares[1].factor == "危険の見落とし" && shares[2].factor == "評価の誤り",
           "shares must keep input order");
    double sum = 0.0;
    for (const FactorShare& share : shares) {
        expect(share.share >= 0.0 && share.share <= 1.0, "share must be within [0, 1]");
        sum += share.share;
    }
    expect(near(sum, 1.0, 1e-12), "shares must sum to 1");
    expect(near(shares[0].share, 0.6, 1e-12), "first share must be 0.6");
    expect(near(shares[2].share, 0.1, 1e-12), "last share must be 0.1");
}

/* {
  "責務": "許容誤差内の合計の差を許し、割合は寄与の合計で正規化されることを確認する",
  "処理": [
    "損失と寄与の合計が許容誤差の範囲で異なる場合も受理する",
    "割合の合計が1になることを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": []
} */
void test_tolerance_accepts_small_difference() {
    const std::vector<FactorContribution> contributions{{"評価の誤り", 1.0}, {"読み抜け", 2.0}};
    const double total = 3.0 + 5e-10;
    const std::vector<FactorShare> shares = compute_shares(total, contributions, DecompositionConfig{});
    double sum = 0.0;
    for (const FactorShare& share : shares)
        sum += share.share;
    expect(near(sum, 1.0, 1e-12), "normalized shares must sum to 1 within tolerance");
}

/* {
  "責務": "合計と損失の差が許容誤差を超える場合を拒否することを確認する",
  "処理": [
    "差が許容誤差より大きい分解を拒否する",
    "許容誤差を広げれば受理されることを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": []
} */
void test_mismatch_is_rejected() {
    const std::vector<FactorContribution> contributions{{"読み抜け", 1.0}, {"評価の誤り", 1.0}};
    expect(throws_invalid([&] { validate_decomposition(3.0, contributions, DecompositionConfig{}); }),
           "mismatched total must be rejected");
    DecompositionConfig loose;
    loose.tolerance = 1.5;
    expect(!throws_invalid([&] { validate_decomposition(3.0, contributions, loose); }),
           "mismatch within a wider tolerance must be accepted");
}

/* {
  "責務": "寄与の値と名前の不正を拒否することを確認する",
  "処理": [
    "負の寄与、非有限の寄与、空の名前、重複した名前を拒否する",
    "非有限の損失と負の許容誤差を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": []
} */
void test_invalid_inputs_are_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const DecompositionConfig config{};
    const std::vector<FactorContribution> negative{{"読み抜け", -1.0}, {"評価の誤り", 2.0}};
    const std::vector<FactorContribution> not_a_number{{"読み抜け", nan}};
    const std::vector<FactorContribution> infinite{{"読み抜け", inf}};
    const std::vector<FactorContribution> empty_name{{"", 1.0}};
    const std::vector<FactorContribution> duplicate{{"読み抜け", 1.0}, {"読み抜け", 1.0}};

    expect(throws_invalid([&] { validate_decomposition(1.0, negative, config); }),
           "negative contribution must be rejected");
    expect(throws_invalid([&] { validate_decomposition(nan, not_a_number, config); }),
           "NaN contribution must be rejected");
    expect(throws_invalid([&] { validate_decomposition(inf, infinite, config); }),
           "infinite contribution must be rejected");
    expect(throws_invalid([&] { validate_decomposition(1.0, empty_name, config); }),
           "empty factor name must be rejected");
    expect(throws_invalid([&] { validate_decomposition(2.0, duplicate, config); }),
           "duplicate factor name must be rejected");
    expect(throws_invalid([&] { validate_decomposition(nan, {}, config); }), "NaN total must be rejected");
    expect(throws_invalid([&] { validate_decomposition(-1.0, {}, config); }), "negative total must be rejected");
    DecompositionConfig negative_tolerance;
    negative_tolerance.tolerance = -1.0;
    expect(throws_invalid([&] { validate_decomposition(0.0, {}, negative_tolerance); }),
           "negative tolerance must be rejected");
}

/* {
  "責務": "寄与の合計が0の時は割合を定義せず空を返すことを確認する",
  "処理": [
    "損失0で寄与が空の場合に空の割合を返すか確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": []
} */
void test_zero_total_gives_no_shares() {
    const std::vector<FactorShare> shares = compute_shares(0.0, {}, DecompositionConfig{});
    expect(shares.empty(), "zero total must give no shares");
}

/* {
  "責務": "実際の手の損失が、後知恵の最善との差として求まることを確認する",
  "処理": [
    "差が正の場合に損失を返す",
    "差が0の場合に0を返す",
    "差が負の場合と非有限の場合を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": []
} */
void test_total_loss_of_move() {
    expect(near(total_loss_of_move(150.0, 90.0), 60.0, 1e-12), "loss must be best minus played");
    expect(near(total_loss_of_move(150.0, 150.0), 0.0, 1e-12), "equal values must give zero loss");
    expect(throws_invalid([] { total_loss_of_move(90.0, 150.0); }), "negative loss must be rejected");
    expect(throws_invalid([] { total_loss_of_move(std::numeric_limits<double>::quiet_NaN(), 0.0); }),
           "non-finite value must be rejected");
}

} // namespace

int main() {
    test_shares_sum_to_one();
    test_tolerance_accepts_small_difference();
    test_mismatch_is_rejected();
    test_invalid_inputs_are_rejected();
    test_zero_total_gives_no_shares();
    test_total_loss_of_move();
    std::cout << "regret_decomposition_test: ok\n";
    return 0;
}
