#include "kadoka/information_gain/information_gain.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

using kadoka::information_gain::BranchEstimate;
using kadoka::information_gain::InformationGainPolicy;

/* {
  "責務": "[check: 条件がfalseならテストを失敗させる]",
  "処理": "[1: 失敗理由を例外で通知する]",
  "引数": "[condition: 検証条件] [message: 失敗理由]",
  "戻り値": "[なし]"
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの値が許容誤差内で等しいかを返す]",
  "処理": "[1: 差の絶対値が1e-9以下なら真にする]",
  "引数": "[a: 比較する値] [b: 比較する値]",
  "戻り値": "[同じとみなせるなら true]"
} */
bool near(const double a, const double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": "[expect_invalid_argument: 不正入力が invalid_argument で拒否されることを検証する]",
  "処理": "[1: 関数を呼び、invalid_argument が出なければ失敗にする]",
  "引数": "[call: 検証する呼び出し]",
  "戻り値": "[なし]"
} */
template <typename Call> void expect_invalid_argument(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

/* {
  "責務": "[test_information_value: 不確かさの減少量が訪問回数とばらつきに従うことを検証する]",
  "処理": [
    "1: 訪問0・prior 1・stddev 2 の golden 値を確認する",
    "2: 訪問が増えるほど減少量が小さくなることを確認する",
    "3: ばらつき0の枝は減少量0になることを確認する",
    "4: 評価値は減少量に影響しないことを確認する"
  ],
  "引数": "[なし]",
  "戻り値": "[なし]"
} */
void test_information_value() {
    const BranchEstimate fresh{0.0, 2.0, 0};
    check(near(kadoka::information_gain::information_value(fresh, 1.0), 2.0 - 2.0 / std::sqrt(2.0)),
          "visits 0 golden value");

    double previous = kadoka::information_gain::information_value(fresh, 1.0);
    for (std::uint64_t visits = 1; visits <= 20; ++visits) {
        const BranchEstimate branch{0.0, 2.0, visits};
        const double current = kadoka::information_gain::information_value(branch, 1.0);
        check(current >= 0.0 && current < previous, "information must decrease as visits grow");
        previous = current;
    }

    const BranchEstimate flat{0.0, 0.0, 0};
    check(near(kadoka::information_gain::information_value(flat, 1.0), 0.0), "zero stddev gives zero information");

    const BranchEstimate high{500.0, 2.0, 3};
    const BranchEstimate low{-500.0, 2.0, 3};
    check(near(kadoka::information_gain::information_value(high, 1.0),
               kadoka::information_gain::information_value(low, 1.0)),
          "evaluation must not change information");
}

/* {
  "責務": "[test_score_and_select: 重み付き和による選択と同点の決め方を検証する]",
  "処理": [
    "1: 評価値の重みだけなら評価の高い枝を選ぶことを確認する",
    "2: 情報価値の重みだけなら調べていない散らばりの大きい枝を選ぶことを確認する",
    "3: 同点なら枝番号の小さい方を選ぶことを確認する",
    "4: 得点が入力順で返ることを確認する"
  ],
  "引数": "[なし]",
  "戻り値": "[なし]"
} */
void test_score_and_select() {
    const std::vector<BranchEstimate> branches{
        {1.0, 0.5, 10},
        {2.0, 0.5, 10},
        {0.5, 3.0, 0},
    };

    const InformationGainPolicy value_only{1.0, 1.0, 0.0};
    check(kadoka::information_gain::select_branch(branches, value_only) == 1, "evaluation-only picks highest value");

    const InformationGainPolicy info_only{1.0, 0.0, 1.0};
    check(kadoka::information_gain::select_branch(branches, info_only) == 2, "information-only picks widest unvisited");

    const auto scores = kadoka::information_gain::score_branches(branches, InformationGainPolicy{1.0, 1.0, 1.0});
    check(scores.size() == branches.size(), "scores keep input size");
    check(near(scores[1].score, 2.0 + scores[1].information), "score is weighted sum");

    const std::vector<BranchEstimate> ties{
        {1.0, 1.0, 4},
        {1.0, 1.0, 4},
        {1.0, 1.0, 4},
    };
    check(kadoka::information_gain::select_branch(ties) == 0, "ties pick the smallest index");

    const std::vector<BranchEstimate> none;
    check(kadoka::information_gain::score_branches(none).empty(), "empty input gives empty scores");
}

/* {
  "責務": "[test_invalid_inputs: 不正な設定・枝・空入力が拒否されることを検証する]",
  "処理": "[1: prior・重み・評価値・ばらつき・空入力・得点の溢れを順に与え、invalid_argument または overflow_error になることを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]"
} */
void test_invalid_inputs() {
    const std::vector<BranchEstimate> one{{1.0, 1.0, 0}};
    const double nan = std::nan("");
    const double inf = HUGE_VAL;

    expect_invalid_argument([&] { (void)kadoka::information_gain::information_value(one[0], 0.0); });
    expect_invalid_argument([&] { (void)kadoka::information_gain::information_value(one[0], inf); });
    expect_invalid_argument(
        [&] { (void)kadoka::information_gain::information_value(BranchEstimate{0.0, -1.0, 0}, 1.0); });
    expect_invalid_argument(
        [&] { (void)kadoka::information_gain::information_value(BranchEstimate{0.0, nan, 0}, 1.0); });
    expect_invalid_argument([&] { (void)kadoka::information_gain::select_branch({}); });
    expect_invalid_argument([&] { (void)kadoka::information_gain::score_branches(one, {0.0, 1.0, 1.0}); });
    expect_invalid_argument([&] { (void)kadoka::information_gain::score_branches(one, {1.0, -1.0, 1.0}); });
    expect_invalid_argument([&] { (void)kadoka::information_gain::score_branches(one, {1.0, 1.0, nan}); });
    expect_invalid_argument(
        [&] { (void)kadoka::information_gain::score_branches(std::vector<BranchEstimate>{{nan, 1.0, 0}}, {}); });
    expect_invalid_argument(
        [&] { (void)kadoka::information_gain::score_branches(std::vector<BranchEstimate>{{0.0, inf, 0}}, {}); });

    bool overflow_rejected = false;
    try {
        (void)kadoka::information_gain::score_branches(std::vector<BranchEstimate>{{1e308, 0.0, 0}},
                                                       InformationGainPolicy{1.0, 1e308, 0.0});
    } catch (const std::overflow_error&) {
        overflow_rejected = true;
    }
    check(overflow_rejected, "non-finite score must be rejected");
}

/* {
  "責務": "[main: 情報価値の減少量・重み付き選択・同点規則・不正入力を検査する]",
  "処理": [
    "1: 減少量の検証を行う",
    "2: 重み付き和と同点規則の検証を行う",
    "3: 不正入力の検証を行う"
  ],
  "引数": "[なし]",
  "戻り値": "[成功なら0、失敗なら1]"
} */
int main() {
    try {
        test_information_value();
        test_score_and_select();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_information_gain_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_information_gain_test passed\n";
    return 0;
}
