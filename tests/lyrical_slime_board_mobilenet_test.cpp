#include "kadoka/lyrical_slime/board_mobilenet.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::lyrical_slime;

namespace {

int g_failures = 0;

/*
{
  "責務": {
    "require": "条件を1件の検証として数え、失敗を行番号つきで標準エラーへ出す"
  },
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": "失敗時に標準エラーへ出力し、失敗数を増やす"
}
*/
void require(bool condition, const char* text, int line) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED line " << line << ": " << text << "\n";
    }
}

#define REQUIRE(cond) require((cond), #cond, __LINE__)

/*
{
  "責務": {
    "expect_throws_invalid_argument": "関数がstd::invalid_argumentを投げることを検証する"
  },
  "引数": {
    "action": "検証する処理",
    "line": "呼び出し行"
  },
  "副作用": "期待と違えば失敗数を増やす"
}
*/
template <typename Action> void expect_throws_invalid_argument(Action action, int line) {
    try {
        action();
        require(false, "std::invalid_argument was expected", line);
    } catch (const std::invalid_argument&) {
        require(true, "", line);
    }
}

#define EXPECT_THROWS(expr) expect_throws_invalid_argument([&]() { expr; }, __LINE__)

/*
{
  "責務": {
    "test_depthwise_impulse": "depthwise 3x3 の全1カーネルに単一のインパルスを入れると、中心の3x3だけが1になることを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_depthwise_impulse() {
    std::vector<float> input(kBoardArea, 0.0f);
    input[4 * kBoardSide + 4] = 1.0f;
    const std::vector<float> weight(9, 1.0f);
    const std::vector<float> bias(1, 0.0f);
    const std::vector<float> out = depthwise_conv_same(input, 1, 3, weight, bias);
    REQUIRE(out.size() == static_cast<std::size_t>(kBoardArea));
    int ones = 0;
    bool centered = true;
    for (int y = 0; y < kBoardSide; ++y) {
        for (int x = 0; x < kBoardSide; ++x) {
            const bool inside = std::abs(y - 4) <= 1 && std::abs(x - 4) <= 1;
            const float v = out[static_cast<std::size_t>(y * kBoardSide + x)];
            if (inside && std::abs(v - 1.0f) > 1e-6f) {
                centered = false;
            }
            if (!inside && std::abs(v) > 1e-6f) {
                centered = false;
            }
            if (v > 0.5f) {
                ++ones;
            }
        }
    }
    REQUIRE(centered);
    REQUIRE(ones == 9);
}

/*
{
  "責務": {
    "test_depthwise_edge_clipping": "盤の端では外側を0として扱い、パディングで大きさが変わらないことを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_depthwise_edge_clipping() {
    const std::vector<float> input(kBoardArea, 1.0f);
    const std::vector<float> weight(9, 1.0f);
    const std::vector<float> bias(1, 0.0f);
    const std::vector<float> out = depthwise_conv_same(input, 1, 3, weight, bias);
    // 左上の角は 2x2 の有効な入力だけを足すので 4、中央は 9
    REQUIRE(std::abs(out[0] - 4.0f) < 1e-6f);
    REQUIRE(std::abs(out[4 * kBoardSide + 4] - 9.0f) < 1e-6f);
}

/*
{
  "責務": {
    "test_conv_1x1_known_values": "1x1 畳み込みが重み付き和とバイアスを正しく計算することを手計算の値で確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_conv_1x1_known_values() {
    std::vector<float> input(2 * kBoardArea, 0.0f);
    for (int i = 0; i < kBoardArea; ++i) {
        input[static_cast<std::size_t>(i)] = 1.0f;              // 第0チャンネル
        input[static_cast<std::size_t>(kBoardArea + i)] = 3.0f; // 第1チャンネル
    }
    const std::vector<float> weight = {2.0f, -1.0f};
    const std::vector<float> bias = {0.5f};
    const std::vector<float> out = conv_same(input, 2, 1, 1, weight, bias);
    // 2*1 + (-1)*3 + 0.5 = -0.5
    bool all_match = out.size() == static_cast<std::size_t>(kBoardArea);
    for (float v : out) {
        if (std::abs(v + 0.5f) > 1e-6f) {
            all_match = false;
        }
    }
    REQUIRE(all_match);
}

/*
{
  "責務": {
    "test_kernel_and_size_validation": "畳み込みの引数の大きさと偶数カーネルを拒否することを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_kernel_and_size_validation() {
    const std::vector<float> input(kBoardArea, 0.0f);
    EXPECT_THROWS(depthwise_conv_same(input, 1, 2, std::vector<float>(4, 0.0f), std::vector<float>(1, 0.0f)));
    EXPECT_THROWS(conv_same(std::vector<float>(10, 0.0f), 1, 1, 1, {1.0f}, {0.0f}));
    EXPECT_THROWS(conv_same(input, 1, 1, 3, {1.0f}, {0.0f}));
}

/*
{
  "責務": {
    "test_forward_shape_and_range": "既定設定で順伝播すると、Policy の要素数が 81 × policy_channels、Value が [-1, 1] に収まることを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_forward_shape_and_range() {
    const BoardMobileNetConfig config;
    const BoardMobileNet model(config, 1234U);
    std::vector<float> planes(static_cast<std::size_t>(config.input_channels) * kBoardArea, 0.5f);
    const PolicyValueOutput out = model.forward(planes);
    REQUIRE(out.policy_logits.size() == static_cast<std::size_t>(kBoardArea * config.policy_channels));
    REQUIRE(out.value >= -1.0f && out.value <= 1.0f);
    bool finite = std::isfinite(out.value);
    for (float v : out.policy_logits) {
        finite = finite && std::isfinite(v);
    }
    REQUIRE(finite);
}

/*
{
  "責務": {
    "test_same_seed_is_deterministic": "同じ seed と設定なら出力が完全に一致し、seed が違えば出力が変わることを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_same_seed_is_deterministic() {
    const BoardMobileNetConfig config;
    std::vector<float> planes(static_cast<std::size_t>(config.input_channels) * kBoardArea, 0.0f);
    for (std::size_t i = 0; i < planes.size(); i += 7) {
        planes[i] = 1.0f;
    }
    const BoardMobileNet a(config, 42U);
    const BoardMobileNet b(config, 42U);
    const BoardMobileNet c(config, 43U);
    const PolicyValueOutput oa = a.forward(planes);
    const PolicyValueOutput ob = b.forward(planes);
    const PolicyValueOutput oc = c.forward(planes);
    REQUIRE(oa.policy_logits == ob.policy_logits);
    REQUIRE(oa.value == ob.value);
    REQUIRE(oa.policy_logits != oc.policy_logits);
}

/*
{
  "責務": {
    "test_invalid_inputs_are_rejected": "設定値が 0 以下の時と、入力の大きさが合わない時に例外を投げることを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_invalid_inputs_are_rejected() {
    BoardMobileNetConfig bad;
    bad.width = 0;
    EXPECT_THROWS((void)BoardMobileNet(bad, 1U));
    BoardMobileNetConfig config;
    const BoardMobileNet model(config, 1U);
    EXPECT_THROWS(model.forward(std::vector<float>(3, 0.0f)));
}

/*
{
  "責務": {
    "test_scale_presets_grow_monotonically": "XS から L まで幅・段数・パラメータ数が単調に増えることを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_scale_presets_grow_monotonically() {
    const LyricalScale scales[] = {LyricalScale::XS, LyricalScale::S, LyricalScale::M, LyricalScale::L};
    const int expected_widths[] = {16, 24, 32, 40};
    std::size_t previous = 0;
    for (int i = 0; i < 4; ++i) {
        const BoardMobileNetConfig config = preset_config(scales[i], 32);
        REQUIRE(config.width == expected_widths[i]);
        const BoardMobileNet model(config, 7U);
        const std::size_t count = model.parameter_count();
        REQUIRE(count > previous);
        previous = count;
    }
}

/*
{
  "責務": {
    "test_activation_values": "ReLU6 と h-swish の既知の値（境界と中間値）が手計算と一致することを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_activation_values() {
    REQUIRE(activate(-1.0f, BlockActivation::ReLU6) == 0.0f);
    REQUIRE(activate(7.0f, BlockActivation::ReLU6) == 6.0f);
    REQUIRE(activate(-4.0f, BlockActivation::HSwish) == 0.0f);
    REQUIRE(activate(3.0f, BlockActivation::HSwish) == 3.0f);
    REQUIRE(activate(-1.5f, BlockActivation::HSwish) == -0.375f);
    REQUIRE(std::fabs(activate(1.0f, BlockActivation::HSwish) - 4.0f / 6.0f) < 1e-6f);
}

/*
{
  "責務": {
    "test_se_adds_expected_parameters_and_runs": "SE を入れるとパラメータ数が式どおり増え、出力は有限で決定的であり、SE なしと出力が変わることを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_se_adds_expected_parameters_and_runs() {
    const BoardMobileNetConfig plain_config = preset_config(LyricalScale::S, 32);
    BoardMobileNetConfig se_config = plain_config;
    se_config.use_se = true;
    const BoardMobileNet plain(plain_config, 5U);
    const BoardMobileNet with_se(se_config, 5U);

    const auto expanded = static_cast<std::size_t>(plain_config.width * plain_config.expansion);
    const auto hidden = expanded / static_cast<std::size_t>(plain_config.se_reduction);
    const std::size_t per_block = hidden * expanded + hidden + expanded * hidden + expanded;
    REQUIRE(with_se.parameter_count() ==
            plain.parameter_count() + static_cast<std::size_t>(plain_config.block_count) * per_block);

    std::vector<float> planes(static_cast<std::size_t>(plain_config.input_channels) * kBoardArea, 0.0f);
    for (std::size_t i = 0; i < planes.size(); i += 5) {
        planes[i] = 1.0f;
    }
    const PolicyValueOutput first = with_se.forward(planes);
    const PolicyValueOutput second = with_se.forward(planes);
    REQUIRE(first.policy_logits.size() == static_cast<std::size_t>(plain_config.policy_channels) * kBoardArea);
    REQUIRE(first.value >= -1.0f && first.value <= 1.0f);
    REQUIRE(first.policy_logits == second.policy_logits);
    REQUIRE(first.policy_logits != plain.forward(planes).policy_logits);
}

/*
{
  "責務": {
    "test_hswish_changes_output_and_bad_se_is_rejected": "h-swish の選択で出力が変わり、SE の縮小率が 0 以下なら例外を投げることを確かめる"
  },
  "副作用": "検証結果を失敗数へ反映する"
}
*/
void test_hswish_changes_output_and_bad_se_is_rejected() {
    const BoardMobileNetConfig relu_config;
    BoardMobileNetConfig hswish_config;
    hswish_config.activation = BlockActivation::HSwish;
    std::vector<float> planes(static_cast<std::size_t>(relu_config.input_channels) * kBoardArea, 0.0f);
    for (std::size_t i = 0; i < planes.size(); i += 3) {
        planes[i] = 1.0f;
    }
    const BoardMobileNet relu_model(relu_config, 9U);
    const BoardMobileNet hswish_model(hswish_config, 9U);
    REQUIRE(relu_model.forward(planes).policy_logits != hswish_model.forward(planes).policy_logits);

    BoardMobileNetConfig bad;
    bad.use_se = true;
    bad.se_reduction = 0;
    EXPECT_THROWS((void)BoardMobileNet(bad, 1U));
}

} // namespace

int main() {
    test_depthwise_impulse();
    test_depthwise_edge_clipping();
    test_conv_1x1_known_values();
    test_kernel_and_size_validation();
    test_forward_shape_and_range();
    test_same_seed_is_deterministic();
    test_invalid_inputs_are_rejected();
    test_scale_presets_grow_monotonically();
    test_activation_values();
    test_se_adds_expected_parameters_and_runs();
    test_hswish_changes_output_and_bad_se_is_rejected();
    if (g_failures != 0) {
        std::cerr << g_failures << " checks failed\n";
        return 1;
    }
    std::cout << "lyrical_slime_board_mobilenet_test: all checks passed\n";
    return 0;
}
