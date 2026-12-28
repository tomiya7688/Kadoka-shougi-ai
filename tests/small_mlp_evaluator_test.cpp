#include "kadoka/alpha_beta/feature_accumulator.hpp"
#include "kadoka/alpha_beta/small_mlp_evaluator.hpp"

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::alpha_beta;
using kadoka::shogi::Position;

/* {
  "責務": "[require: 条件が偽なら失敗理由つきで例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[expect_throw: 処理が例外を投げることを確かめる]",
  "引数": "[action: 試す処理] [message: 失敗理由]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[例外が投げられなければ runtime_error]"
} */
void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[active_black_features: 平手の初期局面で先手の視点の有効な特徴を求める（期待値の計算に使う）]",
  "引数": "[なし]",
  "戻り値": "[active: 有効な特徴の添字の列]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::vector<std::size_t> active_black_features(const Position& pos) {
    std::vector<std::size_t> active;
    collect_active_features(pos, kadoka::shogi::Color::Black, active);
    return active;
}

/* {
  "責務": "[make_mlp: 同じ値で重みを作る（隠れ層の幅、特徴ごとの値、バイアス、出力の重みを指定する）]",
  "引数": "[hidden: 隠れ層の幅] [input_value: 全特徴の重み（特徴×隠れ層の表の全要素）] [input_bias: 隠れ層のバイアス] [output: 出力の重み] [output_bias: 出力のバイアス]",
  "戻り値": "[weights: 作った重み]",
  "副作用": "[なし]",
  "エラー": "[大きさが合わなければ invalid_argument]"
} */
std::shared_ptr<const MlpWeights> make_mlp(std::size_t hidden, float input_value, std::vector<float> input_bias,
                                           std::vector<float> output, float output_bias) {
    return std::make_shared<const MlpWeights>(hidden, std::vector<float>(kFeatureCount * hidden, input_value),
                                              std::move(input_bias), std::move(output), output_bias);
}

/* {
  "責務": "[test_invalid_construction: 不正な重みと null の評価器を拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void test_invalid_construction() {
    expect_throw([] { MlpWeights(0, {}, {}, {}, 0.0f); }, "hidden 0 must be rejected");
    expect_throw([] { MlpWeights(1, std::vector<float>(kFeatureCount - 1, 0.0f), {0.0f}, {0.0f}, 0.0f); },
                 "wrong input table size must be rejected");
    expect_throw([] { MlpWeights(1, std::vector<float>(kFeatureCount, 0.0f), {0.0f, 0.0f}, {0.0f}, 0.0f); },
                 "wrong bias size must be rejected");
    expect_throw([] { MlpWeights(1, std::vector<float>(kFeatureCount, 0.0f), {0.0f}, {0.0f, 0.0f}, 0.0f); },
                 "wrong output size must be rejected");
    expect_throw(
        [] {
            std::vector<float> input(kFeatureCount, 0.0f);
            input[3] = std::nanf("");
            MlpWeights(1, input, {0.0f}, {0.0f}, 0.0f);
        },
        "NaN weight must be rejected");
    expect_throw([] { MlpWeights(1, std::vector<float>(kFeatureCount, 0.0f), {0.0f}, {0.0f}, HUGE_VALF); },
                 "infinite output bias must be rejected");
    expect_throw([] { SmallMlpEvaluator(nullptr); }, "null weights must be rejected");
}

/* {
  "責務": "[test_known_values: 手で計算できる値と一致することを確かめる（隠れ層の幅 2、行優先の表、バイアス、出力）]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[一致しなければ runtime_error]"
} */
void test_known_values() {
    const Position start = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    const auto active = active_black_features(start);
    require(active.size() == 40, "start position must have 40 active board features");

    // 列0 は有効な特徴の行だけ 0.5、列1 は 0。バイアスは [0, 1]、出力は [3, 5]、出力のバイアスは 1。
    // 期待: h0 = 0.5 × 40 = 20、h1 = 1、y = 1 + 3×20 + 5×1 = 66。
    std::vector<float> input(kFeatureCount * 2, 0.0f);
    for (const std::size_t f : active)
        input[f * 2] = 0.5f;
    const auto weights = std::make_shared<const MlpWeights>(2, input, std::vector<float>{0.0f, 1.0f},
                                                            std::vector<float>{3.0f, 5.0f}, 1.0f);
    require(SmallMlpEvaluator(weights).evaluate(start) == 66, "known value 66 must match");
}

/* {
  "責務": "[test_relu_and_rounding: ReLU（負の隠れ層は 0）と最も近い整数への丸め（半分は 0 から遠ざける）を確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[一致しなければ runtime_error]"
} */
void test_relu_and_rounding() {
    const Position start = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");

    // 隠れ層が負なので 0 に切られ、出力はバイアスの 1 だけになる。
    require(SmallMlpEvaluator(make_mlp(1, -1.0f, {0.0f}, {3.0f}, 1.0f)).evaluate(start) == 1,
            "negative hidden must be clipped by ReLU");

    // 隠れ層を 0 にして、出力のバイアスだけを丸める。
    require(SmallMlpEvaluator(make_mlp(1, 0.0f, {0.0f}, {0.0f}, 0.5f)).evaluate(start) == 1,
            "0.5 must round away from zero to 1");
    require(SmallMlpEvaluator(make_mlp(1, 0.0f, {0.0f}, {0.0f}, -0.5f)).evaluate(start) == -1,
            "-0.5 must round away from zero to -1");
    require(SmallMlpEvaluator(make_mlp(1, 0.0f, {0.0f}, {0.0f}, 0.49f)).evaluate(start) == 0, "0.49 must round to 0");
}

/* {
  "責務": "[test_limit: 出力が ±kLearnedScoreLimit に丸められることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[一致しなければ runtime_error]"
} */
void test_limit() {
    const Position start = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    require(SmallMlpEvaluator(make_mlp(1, 0.0f, {0.0f}, {0.0f}, 2000000.0f)).evaluate(start) == kLearnedScoreLimit,
            "large positive output must clamp to the limit");
    require(SmallMlpEvaluator(make_mlp(1, 0.0f, {0.0f}, {0.0f}, -2000000.0f)).evaluate(start) == -kLearnedScoreLimit,
            "large negative output must clamp to -limit");
}

/* {
  "責務": "[test_non_finite_output: 隠れ層が無限大で出力が NaN になる場合に、値を返さず失敗することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[失敗しなければ runtime_error]"
} */
void test_non_finite_output() {
    const Position start = Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1");
    // 有限の重みでも、40 個の 3e38 の和は無限大になる。出力の重みが 0 なので 0 × 無限大 = NaN で、値を返してはならない。
    const SmallMlpEvaluator evaluator(make_mlp(1, 3.0e38f, {0.0f}, {0.0f}, 0.0f));
    expect_throw([&] { (void)evaluator.evaluate(start); }, "non-finite output must not produce a score");
}

} /* namespace */

int main() {
    try {
        test_invalid_construction();
        test_known_values();
        test_relu_and_rounding();
        test_limit();
        test_non_finite_output();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "small_mlp_evaluator_test failed: %s\n", error.what());
        return 1;
    }
    std::puts("small_mlp_evaluator_test: all checks passed");
    return 0;
}
