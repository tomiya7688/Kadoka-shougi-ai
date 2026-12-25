#include "kadoka/weed/board_convnext.hpp"
#include "kadoka/weed/head_trainer.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::weed;

/*
{
  "責務": {
    "check": "条件が false ならテストを失敗させる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: false なら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で等しいかを判定する"
  },
  "処理": [
    "1: 差の絶対値を求める",
    "2: 許容差以下なら真を返す"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容差"
  },
  "戻り値": [
    "許容差内なら真"
  ]
}
*/
bool near(const double a, const double b, const double tolerance) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "expect_throw": "関数が std::invalid_argument を投げることを確認する"
  },
  "処理": [
    "1: 関数を実行する",
    "2: std::invalid_argument が投げられなければ失敗させる"
  ],
  "引数": {
    "fn": "実行する関数",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
template <typename Fn> void expect_throw(Fn fn, const char* message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {
    "make_planes": "決定的な擬似乱数で入力 planes を作る"
  },
  "処理": [
    "1: 線形合同法で 0 から 1 の値を作る",
    "2: input_planes x 81 の配列に詰める"
  ],
  "引数": {
    "input_planes": "入力 planes の数",
    "seed": "擬似乱数の種"
  },
  "戻り値": [
    "入力 planes"
  ]
}
*/
std::vector<float> make_planes(const uint32_t input_planes, const uint32_t seed) {
    std::vector<float> planes(static_cast<std::size_t>(input_planes) * kBoardSquares);
    uint32_t state = seed * 2654435761u + 1u;
    for (auto& v : planes) {
        state = state * 1664525u + 1013904223u;
        v = static_cast<float>(state >> 8) / 16777216.0f;
    }
    return planes;
}

/*
{
  "責務": {
    "small_spec": "試験用の小さい構成（CPU で速く動く大きさ）を作る"
  },
  "処理": [
    "1: 入力 planes 2、channels 8、blocks 2、Policy 20 を設定する"
  ],
  "引数": {
    "kernel_size": "depthwise のカーネルの一辺",
    "use_grn": "GRN を使うか",
    "use_layer_scale": "LayerScale を使うか"
  },
  "戻り値": [
    "試験用の構成"
  ]
}
*/
BoardConvNeXtSpec small_spec(const uint32_t kernel_size, const bool use_grn, const bool use_layer_scale) {
    BoardConvNeXtSpec spec;
    spec.input_planes = 2;
    spec.channels = 8;
    spec.blocks = 2;
    spec.kernel_size = kernel_size;
    spec.expansion_ratio = 4;
    spec.use_grn = use_grn;
    spec.use_layer_scale = use_layer_scale;
    spec.downsample = DownsampleMode::kNone;
    spec.policy_size = 20;
    return spec;
}

/*
{
  "責務": {
    "test_spec_validation": "構成の検査（kernel・downsample・0 の値）を確認する"
  },
  "処理": [
    "1: 正しい構成が通ることを確認する",
    "2: kernel 4、kernel 9、0 の値が拒否されることを確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_spec_validation() {
    validate_spec(small_spec(3, false, true));
    validate_spec(small_spec(5, true, false));
    validate_spec(small_spec(7, true, true));
    expect_throw([] { validate_spec(small_spec(4, false, false)); }, "kernel 4 は拒否されるべきです");
    expect_throw([] { validate_spec(small_spec(9, false, false)); }, "kernel 9 は v0 で拒否されるべきです");
    expect_throw(
        [] {
            BoardConvNeXtSpec spec = small_spec(3, false, false);
            spec.channels = 0;
            validate_spec(spec);
        },
        "channels 0 は拒否されるべきです");
    expect_throw(
        [] {
            BoardConvNeXtSpec spec = small_spec(3, false, false);
            spec.policy_size = 0;
            validate_spec(spec);
        },
        "policy_size 0 は拒否されるべきです");
}

/*
{
  "責務": {
    "test_weed_scales": "S・M・L・XL の channels と blocks が Issue #398 の初期グリッドと一致することを確認する"
  },
  "処理": [
    "1: 各規模の spec を作る",
    "2: channels と blocks を比べる",
    "3: 作った spec が検査を通ることを確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_weed_scales() {
    const auto s = make_weed_spec(WeedScale::kS, 2, 10);
    const auto m = make_weed_spec(WeedScale::kM, 2, 10);
    const auto l = make_weed_spec(WeedScale::kL, 2, 10);
    const auto xl = make_weed_spec(WeedScale::kXL, 2, 10);
    check(s.channels == 96 && s.blocks == 8, "S は 96ch x 8 blocks であるべきです");
    check(m.channels == 128 && m.blocks == 12, "M は 128ch x 12 blocks であるべきです");
    check(l.channels == 192 && l.blocks == 16, "L は 192ch x 16 blocks であるべきです");
    check(xl.channels == 256 && xl.blocks == 20, "XL は 256ch x 20 blocks であるべきです");
    for (const auto& spec : {s, m, l, xl}) {
        validate_spec(spec);
        check(spec.downsample == DownsampleMode::kNone, "v0 の既定は縮小なしであるべきです");
        check(spec.input_planes == 2 && spec.policy_size == 10, "入力と Policy の数が引数どおりであるべきです");
    }
    // 大きい規模は算出だけを行う（CPU の推論はしない）
    check(count_parameters(xl) > count_parameters(s), "XL の parameter 数は S より多いべきです");
}

/*
{
  "責務": {
    "test_parameter_count_matches_model": "解析的な parameter 数が実際のモデルの配列の合計と一致することを確認する"
  },
  "処理": [
    "1: GRN と LayerScale の組み合わせ、kernel 3・5・7 のモデルを作る",
    "2: 解析的な数と parameter_count を比べる"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_parameter_count_matches_model() {
    const uint32_t kernels[] = {3, 5, 7};
    const bool flags[] = {false, true};
    for (const uint32_t k : kernels) {
        for (const bool grn : flags) {
            for (const bool ls : flags) {
                const auto spec = small_spec(k, grn, ls);
                const BoardConvNeXtModel model(spec, 1);
                check(model.parameter_count() == count_parameters(spec),
                      "parameter 数の解析値と実際の配列の合計が一致しません");
            }
        }
    }
}

/*
{
  "責務": {
    "test_depthwise_same_padding": "depthwise conv が zero padding の same で、中心だけ1のカーネルは入力を返すことを確認する"
  },
  "処理": [
    "1: 中心だけ 1 のカーネル（k=5）を作る",
    "2: 入力と出力が一致することを確認する",
    "3: 端の升で盤外の値が混ざらないことを、盤外側だけ 1 のカーネルで確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_depthwise_same_padding() {
    const std::size_t k = 5;
    std::vector<float> input(kBoardSquares);
    for (std::size_t p = 0; p < kBoardSquares; ++p)
        input[p] = static_cast<float>(p + 1);
    std::vector<float> center(k * k, 0.0f);
    center[(k / 2) * k + k / 2] = 1.0f;
    const std::vector<float> zero_bias(1, 0.0f);
    const auto out = depthwise_same_conv(input, center, zero_bias, 1, k);
    for (std::size_t p = 0; p < kBoardSquares; ++p)
        check(near(out[p], input[p], 1e-6), "中心だけのカーネルは入力を返すべきです");

    // 左上の升（0,0）で、左上 2x2 だけを見るカーネルは自分と盤内の右・下・右下の和になる
    std::vector<float> corner(k * k, 0.0f);
    corner[(k / 2) * k + k / 2] = 1.0f;
    corner[(k / 2) * k + k / 2 + 1] = 1.0f;       // 右
    corner[(k / 2 + 1) * k + k / 2] = 1.0f;       // 下
    corner[(k / 2 + 1) * k + k / 2 + 1] = 1.0f;   // 右下
    corner[(k / 2 - 1) * k + k / 2 - 1] = 100.0f; // 左上（盤外なので混ざってはいけない）
    const auto out2 = depthwise_same_conv(input, corner, zero_bias, 1, k);
    const double expected = input[0] + input[1] + input[9] + input[10];
    check(near(out2[0], expected, 1e-4), "盤外の値は畳み込みに混ざってはいけません");
}

/*
{
  "責務": {
    "test_residual_identity": "pointwise 射影を0にすると block が恒等になり、block 数に依らず trunk の出力が一致することを確認する"
  },
  "処理": [
    "1: blocks 1 と blocks 2 のモデルを同じ seed で作り、射影の重みとバイアスを0にする",
    "2: 両方の trunk の出力が一致することを確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_residual_identity() {
    auto spec1 = small_spec(3, false, true);
    spec1.blocks = 1;
    auto spec2 = spec1;
    spec2.blocks = 2;
    BoardConvNeXtModel one(spec1, 7);
    BoardConvNeXtModel two(spec2, 7);
    for (auto* model : {&one, &two}) {
        for (auto& bp : model->blocks()) {
            bp.pw2_weight.assign(bp.pw2_weight.size(), 0.0f);
            bp.pw2_bias.assign(bp.pw2_bias.size(), 0.0f);
        }
    }
    const auto planes = make_planes(2, 3);
    const auto a = one.trunk(planes);
    const auto b = two.trunk(planes);
    check(a.size() == b.size(), "trunk の出力の大きさが一致すべきです");
    for (std::size_t i = 0; i < a.size(); ++i)
        check(near(a[i], b[i], 1e-6), "射影を0にした block は恒等であるべきです");
}

/*
{
  "責務": {
    "test_inference_outputs": "推論の出力の大きさ・有限性・WDL の確率の和・同じ seed での再現性を確認する"
  },
  "処理": [
    "1: 推論し、Policy の大きさと WDL の確率の和を確認する",
    "2: 全ての値が有限であることを確認する",
    "3: 同じ seed のモデルが同じ出力を返し、別の seed では異なることを確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_inference_outputs() {
    const auto spec = small_spec(5, true, true);
    const BoardConvNeXtModel model(spec, 11);
    const auto planes = make_planes(2, 5);
    const auto out = model.infer(planes);
    check(out.policy_logits.size() == spec.policy_size, "Policy の logits の数は policy_size であるべきです");
    double sum = 0.0;
    for (const float p : out.wdl_probs) {
        check(p >= 0.0f && p <= 1.0f, "WDL の確率は 0 から 1 の範囲であるべきです");
        sum += p;
    }
    check(near(sum, 1.0, 1e-5), "WDL の確率の和は 1 であるべきです");
    for (const float v : out.policy_logits)
        check(std::isfinite(v), "Policy の logits は有限であるべきです");

    const BoardConvNeXtModel same(spec, 11);
    const BoardConvNeXtModel other(spec, 12);
    const auto out_same = same.infer(planes);
    const auto out_other = other.infer(planes);
    check(out.policy_logits == out_same.policy_logits, "同じ seed は同じ出力であるべきです");
    check(out.policy_logits != out_other.policy_logits, "別の seed は別の出力であるべきです");
}

/*
{
  "責務": {
    "test_legal_policy_probabilities": "合法手だけの softmax が和 1 になり、不正な合法手を拒否することを確認する"
  },
  "処理": [
    "1: 合法手 4 つで確率を求め、和が 1 であることを確認する",
    "2: 空の合法手と範囲外の合法手が拒否されることを確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_legal_policy_probabilities() {
    const auto spec = small_spec(3, false, true);
    const BoardConvNeXtModel model(spec, 2);
    const auto out = model.infer(make_planes(2, 9));
    const std::vector<uint32_t> legal = {0, 3, 5, 19};
    const auto probs = legal_policy_probabilities(out, legal);
    check(probs.size() == legal.size(), "確率の数は合法手の数と一致すべきです");
    double sum = 0.0;
    for (const float p : probs)
        sum += p;
    check(near(sum, 1.0, 1e-5), "合法手の確率の和は 1 であるべきです");
    expect_throw([&] { legal_policy_probabilities(out, {}); }, "空の合法手は拒否されるべきです");
    expect_throw([&] { legal_policy_probabilities(out, {20}); }, "範囲外の合法手は拒否されるべきです");
}

/*
{
  "責務": {
    "make_samples": "頭部の学習の試験に使う教師データを決定的に作る"
  },
  "処理": [
    "1: 局面ごとに planes・合法手・教師の手・WDL を作る",
    "2: 教師の手は合法手の先頭にする"
  ],
  "引数": {
    "count": "局面数",
    "policy_size": "Policy の数"
  },
  "戻り値": [
    "教師データの列"
  ]
}
*/
std::vector<TrainSample> make_samples(const std::size_t count, const uint32_t policy_size) {
    std::vector<TrainSample> samples;
    for (std::size_t i = 0; i < count; ++i) {
        TrainSample s;
        s.planes = make_planes(2, static_cast<uint32_t>(100 + i));
        s.legal_moves = {static_cast<uint32_t>(i % 5), static_cast<uint32_t>(5 + i % 3),
                         static_cast<uint32_t>(10 + i % 7), policy_size - 1};
        s.teacher_move = s.legal_moves[0];
        s.wdl = static_cast<uint32_t>(i % 3);
        samples.push_back(std::move(s));
    }
    return samples;
}

/*
{
  "責務": {
    "test_head_training": "trunk を凍結したまま頭部の損失が下がり、trunk の重みが変わらないことを確認する"
  },
  "処理": [
    "1: 小さいモデルと教師データを作る",
    "2: 学習の前の trunk の重みを保存する",
    "3: 学習し、損失が下がることを確認する",
    "4: trunk の重みと 1x1 conv が変わっていないことを確認する",
    "5: 全結合層が変わったことを確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_head_training() {
    const auto spec = small_spec(3, false, true);
    BoardConvNeXtModel model(spec, 4);
    const auto samples = make_samples(6, spec.policy_size);
    const auto trunk_before = model.trunk_weights();
    const auto conv_before = model.policy_head().conv_weight;
    const auto fc_before = model.policy_head().fc_weight;
    const auto value_before = model.value_head().fc_weight;

    HeadTrainConfig config;
    config.learning_rate = 0.05f; // 仮の値 #398
    config.epochs = 30;           // 仮の値 #398
    const HeadTrainReport report = train_heads(model, samples, config);
    check(std::isfinite(report.initial_loss) && std::isfinite(report.final_loss), "損失は有限であるべきです");
    check(report.final_loss < report.initial_loss, "学習後の損失は学習前より小さいべきです");

    check(model.trunk_weights() == trunk_before, "trunk の重みは学習で変わってはいけません");
    check(model.policy_head().conv_weight == conv_before, "Policy の 1x1 conv は凍結されるべきです");
    check(model.policy_head().fc_weight != fc_before, "Policy の全結合層は学習で変わるべきです");
    check(model.value_head().fc_weight != value_before, "Value の全結合層は学習で変わるべきです");
}

/*
{
  "責務": {
    "test_head_training_rejects_bad_input": "頭部の学習が不正な教師データと設定を拒否することを確認する"
  },
  "処理": [
    "1: 空の教師データを拒否する",
    "2: 教師の手が合法手に無い場合を拒否する",
    "3: 学習率 0 と epochs 0 を拒否する",
    "4: WDL の範囲外を拒否する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_head_training_rejects_bad_input() {
    const auto spec = small_spec(3, false, true);
    BoardConvNeXtModel model(spec, 4);
    const auto samples = make_samples(2, spec.policy_size);
    const HeadTrainConfig config;
    expect_throw([&] { train_heads(model, {}, config); }, "空の教師データは拒否されるべきです");

    auto bad_teacher = samples;
    bad_teacher[0].teacher_move = 1; // 合法手は {0, 5, 10, 19} のため 1 は合法手に無い
    expect_throw([&] { train_heads(model, bad_teacher, config); }, "合法手に無い教師の手は拒否されるべきです");

    HeadTrainConfig zero_lr;
    zero_lr.learning_rate = 0.0f;
    expect_throw([&] { train_heads(model, samples, zero_lr); }, "学習率 0 は拒否されるべきです");

    HeadTrainConfig zero_epochs;
    zero_epochs.epochs = 0;
    expect_throw([&] { train_heads(model, samples, zero_epochs); }, "epochs 0 は拒否されるべきです");

    auto bad_wdl = samples;
    bad_wdl[1].wdl = 3;
    expect_throw([&] { train_heads(model, bad_wdl, config); }, "WDL の範囲外は拒否されるべきです");
}

/*
{
  "責務": {
    "test_kernel_cost_order": "kernel が大きいほど推論の積和数が増えることを確認する"
  },
  "処理": [
    "1: kernel 3・5・7 の積和数を求める",
    "2: 大きさの順を確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_kernel_cost_order() {
    const auto k3 = estimate_inference_macs(small_spec(3, false, true));
    const auto k5 = estimate_inference_macs(small_spec(5, false, true));
    const auto k7 = estimate_inference_macs(small_spec(7, false, true));
    check(k3 < k5 && k5 < k7, "kernel が大きいほど積和数は増えるべきです");
}

/*
{
  "責務": {
    "test_matched_param_channels": "目標のパラメータ数に最も近い channels を探索が返すことを確認する"
  },
  "処理": [
    "1: S・M の構成のパラメータ数を目標にすると、そのまま 96・128 channels が返ることを確認する",
    "2: 目標が S の数より 1 大きいときも、近い 96 channels が返ることを確認する",
    "3: 目標が 0 のときは拒否されることを確認する"
  ],
  "引数": {},
  "戻り値": [
    ""
  ]
}
*/
void test_matched_param_channels() {
    const auto base = make_weed_spec(WeedScale::kS, 2, 10);
    const auto target_s = count_parameters(make_weed_spec(WeedScale::kS, 2, 10));
    // 基の構成の blocks が違うと同じ channels にならないため、M は M の構成を基に探す
    const auto base_m = make_weed_spec(WeedScale::kM, 2, 10);
    const auto target_m = count_parameters(base_m);
    check(find_channels_for_param_budget(base, target_s) == 96, "S のパラメータ数から 96 channels を求めるべきです");
    check(find_channels_for_param_budget(base_m, target_m) == 128,
          "M のパラメータ数から 128 channels を求めるべきです");
    check(find_channels_for_param_budget(base, target_s + 1) == 96, "目標に近い 96 channels を返すべきです");
    expect_throw([&] { find_channels_for_param_budget(base, 0); }, "目標 0 は拒否されるべきです");
}

} // namespace

/*
{
  "責務": {
    "main": "ウィードスライム v0（構成・残差・depthwise・推論・頭部の学習）の試験を順に実行する"
  },
  "処理": [
    "1: 各試験を実行する",
    "2: 失敗があれば理由を表示して終了コード 1 を返す"
  ],
  "引数": {},
  "戻り値": [
    "成功なら 0、失敗なら 1"
  ]
}
*/
int main() {
    try {
        test_spec_validation();
        test_weed_scales();
        test_parameter_count_matches_model();
        test_depthwise_same_padding();
        test_residual_identity();
        test_inference_outputs();
        test_legal_policy_probabilities();
        test_head_training();
        test_head_training_rejects_bad_input();
        test_kernel_cost_order();
        test_matched_param_channels();
    } catch (const std::exception& e) {
        std::cerr << "weed_convnext_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "weed_convnext_test passed\n";
    return 0;
}
