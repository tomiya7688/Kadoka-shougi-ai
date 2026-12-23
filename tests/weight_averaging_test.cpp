#include "kadoka/training/weight_averaging.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace training = kadoka::training;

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
    if (!condition)
        throw std::runtime_error(std::string("check failed: ") + label);
}

/*
{
  "責務": {
    "near": "2つの倍精度値が許容誤差内で等しいか判定する"
  },
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "equal": "許容誤差内ならtrue"
  }
}
*/
bool near(double a, double b, double tolerance = 1e-12) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_invalid": "関数がinvalid_argumentを投げることを確かめる"
  },
  "処理": [
    "fn を実行する",
    "invalid_argument が投げられれば成功とする"
  ],
  "引数": {
    "fn": "検査する処理",
    "label": "失敗時に表示する検証名"
  },
  "副作用": {
    "g_checks": "検証件数を1増やす"
  },
  "エラー": {
    "runtime_error": "例外が投げられない、または別の例外のとき"
  }
}
*/
template <typename Fn> void expect_invalid(Fn fn, const char* label) {
    bool thrown = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, label);
}

/*
{
  "責務": {
    "test_ema": "EMAの初期化、減衰率による更新、エラー時の不変性を検証する"
  },
  "処理": [
    "空のemaがcurrentで初期化されることを確かめる",
    "decay=0.5で1回更新した結果を確かめる",
    "不正なdecayと不正な入力が拒否され、emaが変わらないことを確かめる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_ema() {
    std::vector<double> ema;
    const std::vector<double> first{1.0, -2.0};
    training::ema_update(ema, first, 0.5);
    check(ema == first, "空のemaは初回のcurrentで初期化される");

    const std::vector<double> second{3.0, 2.0};
    training::ema_update(ema, second, 0.5);
    check(near(ema[0], 2.0) && near(ema[1], 0.0), "decay=0.5のEMA更新は加重平均になる");

    training::ema_update(ema, second, 0.0);
    check(ema == second, "decay=0のEMAは現在値そのものになる");

    const std::vector<double> before = ema;
    expect_invalid([&] { training::ema_update(ema, second, 1.0); }, "decay=1は拒否される");
    expect_invalid([&] { training::ema_update(ema, second, -0.1); }, "負のdecayは拒否される");
    expect_invalid([&] { training::ema_update(ema, second, std::numeric_limits<double>::quiet_NaN()); },
                   "NaNのdecayは拒否される");
    expect_invalid([&] { training::ema_update(ema, std::vector<double>{1.0}, 0.5); }, "サイズ不一致は拒否される");
    expect_invalid([&] { training::ema_update(ema, std::vector<double>{}, 0.5); }, "空のcurrentは拒否される");
    const std::vector<double> nan_weights{std::numeric_limits<double>::quiet_NaN(), 0.0};
    expect_invalid([&] { training::ema_update(ema, nan_weights, 0.5); }, "有限でない値は拒否される");
    check(ema == before, "失敗時にemaは変更されない");
}

/*
{
  "責務": {
    "test_swa": "SWAの累積平均が単純平均と一致し、エラー時に変更されないことを検証する"
  },
  "処理": [
    "3つの重みを取り込み、回数と算術平均を確かめる",
    "サイズ不一致の取り込みが拒否され、状態が変わらないことを確かめる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_swa() {
    training::SwaAverage average;
    const std::vector<std::vector<double>> samples{{1.0, 10.0}, {2.0, 20.0}, {6.0, 0.0}};
    for (const auto& sample : samples)
        training::swa_add(average, sample);
    check(average.count == 3, "SWAの取り込み回数が3になる");
    check(near(average.weights[0], 3.0) && near(average.weights[1], 10.0), "SWAの累積平均が単純平均と一致する");

    const training::SwaAverage before = average;
    expect_invalid([&] { training::swa_add(average, std::vector<double>{1.0}); }, "SWAのサイズ不一致は拒否される");
    check(average.count == before.count && average.weights == before.weights, "失敗時にSWAの状態は変更されない");
}

/*
{
  "責務": {
    "test_difference": "重みの差の最大絶対値とL2ノルムを検証する"
  },
  "処理": [
    "既知の差（3,4）でL2=5、最大=4を確かめる",
    "同一の重みで差が0になることを確かめる",
    "空とサイズ不一致が拒否されることを確かめる"
  ],
  "副作用": {
    "g_checks": "検証件数を増やす"
  }
}
*/
void test_difference() {
    const std::vector<double> a{0.0, 0.0};
    const std::vector<double> b{-3.0, 4.0};
    const training::WeightDifference diff = training::weight_difference(a, b);
    check(near(diff.max_abs, 4.0), "差の最大絶対値が4になる");
    check(near(diff.l2, 5.0), "差のL2ノルムが5になる");

    const training::WeightDifference same = training::weight_difference(a, a);
    check(near(same.max_abs, 0.0) && near(same.l2, 0.0), "同一の重みの差は0になる");

    expect_invalid([&] { training::weight_difference(a, std::vector<double>{}); }, "空の重みは拒否される");
    expect_invalid([&] { training::weight_difference(a, std::vector<double>{1.0}); }, "サイズ不一致は拒否される");
}

} // namespace

int main() {
    try {
        test_ema();
        test_swa();
        test_difference();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::printf("weight_averaging_test: %d checks passed\n", g_checks);
    return 0;
}
