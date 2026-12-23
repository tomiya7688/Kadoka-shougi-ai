#include "kadoka/return_distribution/return_distribution.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::return_distribution::make_win_draw_loss;
using kadoka::return_distribution::mean;
using kadoka::return_distribution::mix;
using kadoka::return_distribution::ReturnDistribution;
using kadoka::return_distribution::validate_distribution;
using kadoka::return_distribution::variance;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "1: 条件が偽なら例外を送出する",
  "引数": "condition: 期待条件 message: 失敗理由",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの浮動小数が許容誤差内で等しいかを判定する",
  "処理": "1: 差の絶対値を許容誤差と比べる",
  "引数": "left: 左辺 right: 右辺",
  "戻り値": "許容誤差内なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(const double left, const double right) {
    return std::abs(left - right) <= 1e-9;
}

/* {
  "責務": "expect_invalid: 関数が invalid_argument を送出することを確かめる",
  "処理": "1: 関数を実行する 2: invalid_argument が出なければ失敗とする",
  "引数": "action: 実行する処理 message: 失敗理由",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "例外が出ない、または別の例外なら runtime_error"
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "test_win_draw_loss: 勝ち・引き分け・負けから平均と分散を正しく求めることを検証する",
  "処理": "1: 0.5・0.3・0.2 の分布を作る 2: 平均が0.3になることを確かめる 3: 分散を確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_win_draw_loss() {
    const ReturnDistribution distribution = make_win_draw_loss(0.5, 0.3, 0.2);
    require(distribution.support == std::vector<double>({1.0, 0.0, -1.0}), "support order");
    require(near(mean(distribution), 0.3), "mean of win/draw/loss");
    // 分散 = 0.5*(1-0.3)^2 + 0.3*(0-0.3)^2 + 0.2*(-1-0.3)^2 = 0.61
    require(near(variance(distribution), 0.61), "variance of win/draw/loss");
}

/* {
  "責務": "test_point_mass: 確定値の分布は分散0で平均が値そのものになることを検証する",
  "処理": "1: 確率1の一点分布を作る 2: 平均と分散を確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_point_mass() {
    const ReturnDistribution point{{0.25}, {1.0}};
    require(near(mean(point), 0.25), "mean of point mass");
    require(near(variance(point), 0.0), "variance of point mass");
}

/* {
  "責務": "test_invalid_inputs: 非負・合計1・長さ・有限性の違反を拒否することを検証する",
  "処理": "1: 空・長さ不一致・負の確率・合計不足・非有限値を順に与える 2: いずれも invalid_argument になることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void test_invalid_inputs() {
    expect_invalid([] { validate_distribution(ReturnDistribution{{}, {}}); }, "empty distribution");
    expect_invalid([] { validate_distribution(ReturnDistribution{{1.0, 0.0}, {1.0}}); }, "length mismatch");
    expect_invalid([] { validate_distribution(ReturnDistribution{{1.0, 0.0}, {1.5, -0.5}}); }, "negative probability");
    expect_invalid([] { validate_distribution(ReturnDistribution{{1.0, 0.0}, {0.4, 0.4}}); }, "sum is not one");
    expect_invalid([] { validate_distribution(ReturnDistribution{{1.0, 0.0}, {NAN, 1.0}}); }, "NaN probability");
    expect_invalid([] { validate_distribution(ReturnDistribution{{INFINITY, 0.0}, {0.5, 0.5}}); }, "infinite support");
    expect_invalid([] { make_win_draw_loss(0.5, 0.5, 0.5); }, "win/draw/loss sum is not one");
    expect_invalid([] { make_win_draw_loss(-0.1, 0.6, 0.5); }, "negative win/draw/loss");
}

/* {
  "責務": "test_mix: 重みつき和で混合し、平均値が成分の平均値の重みつき和に一致することを検証する",
  "処理": "1: 勝ち寄りと負け寄りの分布を重み0.25・0.75で混ぜる 2: 確率を確かめる 3: 平均の線形性を確かめる 4: 重み・support の不正を拒否する",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_mix() {
    const ReturnDistribution winning = make_win_draw_loss(0.8, 0.1, 0.1);
    const ReturnDistribution losing = make_win_draw_loss(0.2, 0.1, 0.7);
    const std::vector<ReturnDistribution> components{winning, losing};
    const std::vector<double> weights{0.25, 0.75};
    const ReturnDistribution mixed = mix(components, weights);
    require(near(mixed.probabilities[0], 0.25 * 0.8 + 0.75 * 0.2), "mixed win probability");
    require(near(mixed.probabilities[2], 0.25 * 0.1 + 0.75 * 0.7), "mixed loss probability");
    require(near(mean(mixed), 0.25 * mean(winning) + 0.75 * mean(losing)), "mean is linear under mixture");

    expect_invalid([&] { mix(components, std::vector<double>{0.5, 0.6}); }, "weights must sum to one");
    expect_invalid([&] { mix(components, std::vector<double>{-0.5, 1.5}); }, "negative weight");
    expect_invalid([&] { mix(components, std::vector<double>{1.0}); }, "weights length mismatch");

    const ReturnDistribution other_support{{2.0, 0.0, -2.0}, {0.5, 0.2, 0.3}};
    const std::vector<ReturnDistribution> mismatched{winning, other_support};
    expect_invalid([&] { mix(mismatched, weights); }, "support must match");
    expect_invalid([&] { mix(std::span<const ReturnDistribution>{}, std::span<const double>{}); }, "empty components");
}

} // namespace

int main() {
    try {
        test_win_draw_loss();
        test_point_mass();
        test_invalid_inputs();
        test_mix();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_return_distribution_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_return_distribution_test passed\n";
    return 0;
}
