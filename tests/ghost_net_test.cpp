#undef NDEBUG
#include "kadoka/ghost/ghost_module.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi::ghost;

namespace {

/*
{
  "責務": { "near": "浮動小数の比較で、差が許容内なら等しいとみなす" },
  "引数": { "lhs": "比較する一方", "rhs": "比較するもう一方", "eps": "許容差" },
  "戻り値": { "equal": "許容差以内なら true" }
}
*/
bool near(double lhs, double rhs, double eps = 1e-9) {
    return std::fabs(lhs - rhs) <= eps;
}

} // namespace

int main() {
    {
        const GhostModuleSpec spec{.in_channels = 32, .out_channels = 16, .ratio = 2, .cheap_kernel = 3};
        assert(!ghost_module_spec_error(spec).has_value());
        const GhostModuleCost cost = ghost_module_cost(spec);
        assert(cost.intrinsic_channels == 8);
        assert(cost.ghost_channels == 8);
        assert(cost.intrinsic_channels + cost.ghost_channels == spec.out_channels);
        assert(cost.primary_params == 32 * 8);
        assert(cost.cheap_params == 8 * 3 * 3);
        assert(cost.dense_params == 32 * 16);
        assert(cost.primary_macs == cost.primary_params * 81);
        assert(cost.cheap_macs == cost.cheap_params * 81);
        assert(cost.dense_macs == cost.dense_params * 81);
        assert(cost.primary_params + cost.cheap_params < cost.dense_params);
    }

    {
        const GhostModuleSpec spec{.in_channels = 24, .out_channels = 12, .ratio = 1, .cheap_kernel = 5};
        const GhostModuleCost cost = ghost_module_cost(spec);
        assert(cost.intrinsic_channels == 12);
        assert(cost.ghost_channels == 0);
        assert(cost.cheap_params == 0);
        assert(cost.cheap_macs == 0);
        assert(cost.primary_params == cost.dense_params);
    }

    {
        const GhostModuleSpec spec{.in_channels = 8, .out_channels = 10, .ratio = 3, .cheap_kernel = 5};
        const GhostModuleCost cost = ghost_module_cost(spec);
        assert(cost.intrinsic_channels == 4);
        assert(cost.ghost_channels == 6);
        assert(cost.cheap_params == 6 * 5 * 5);
    }

    for (const std::uint32_t ratio : {1u, 2u, 3u, 4u}) {
        for (const std::uint32_t kernel : {3u, 5u}) {
            const GhostModuleSpec spec{.in_channels = 64, .out_channels = 64, .ratio = ratio, .cheap_kernel = kernel};
            assert(!ghost_module_spec_error(spec).has_value());
            const GhostModuleCost cost = ghost_module_cost(spec);
            assert(cost.intrinsic_channels + cost.ghost_channels == 64);
        }
    }

    {
        assert(ghost_module_spec_error(GhostModuleSpec{.in_channels = 0, .out_channels = 4}).has_value());
        assert(ghost_module_spec_error(GhostModuleSpec{.in_channels = 4, .out_channels = 0}).has_value());
        assert(ghost_module_spec_error(GhostModuleSpec{.in_channels = 4, .out_channels = 4, .ratio = 5}).has_value());
        assert(ghost_module_spec_error(GhostModuleSpec{.in_channels = 4, .out_channels = 4, .ratio = 0}).has_value());
        assert(ghost_module_spec_error(GhostModuleSpec{.in_channels = 4, .out_channels = 4, .cheap_kernel = 4})
                   .has_value());
        bool thrown = false;
        try {
            static_cast<void>(ghost_module_cost(GhostModuleSpec{.in_channels = 4, .out_channels = 4, .ratio = 7}));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    {
        assert(near(ghost_utility(0.62, 0.55), 0.07));
        assert(near(ghost_utility(0.50, 0.50), 0.0));
        assert(ghost_utility(0.40, 0.45) < 0.0);
    }

    {
        const std::vector<double> base{1.0, 2.0, 3.0, 4.0};
        const std::vector<double> negated{-1.0, -2.0, -3.0, -4.0};
        const std::vector<double> orthogonal{1.0, -1.0, -1.0, 1.0};
        assert(near(mean_abs_channel_correlation({base, base}), 1.0));
        assert(near(mean_abs_channel_correlation({base, negated}), 1.0));
        assert(near(mean_abs_channel_correlation({base, orthogonal}), 0.0));
    }

    {
        const std::vector<double> constant{3.0, 3.0, 3.0, 3.0};
        const std::vector<double> base{1.0, 2.0, 3.0, 4.0};
        assert(near(mean_abs_channel_correlation({constant, base}), 0.0));
        assert(near(mean_abs_channel_correlation({base}), 0.0));
        assert(near(mean_abs_channel_correlation({{1.0}, {2.0}}), 0.0));
    }

    {
        // 直交する 2 チャンネル（同じ分散）は実効ランク 2 になる
        const std::vector<double> plus{1.0, -1.0, 1.0, -1.0};
        const std::vector<double> minus{1.0, 1.0, -1.0, -1.0};
        assert(near(effective_rank({plus, minus}), 2.0, 1e-6));
    }

    {
        // 同じ特徴の複製は 1 本に潰れて実効ランク 1 になる
        const std::vector<double> base{1.0, 2.0, 3.0, 4.0};
        assert(near(effective_rank({base, base, base}), 1.0, 1e-6));
        assert(near(effective_rank({base, {2.0, 4.0, 6.0, 8.0}}), 1.0, 1e-6));
    }

    {
        // 定数チャンネルは分散 0 なので寄与せず、全部定数なら 0 になる
        const std::vector<double> constant{3.0, 3.0, 3.0, 3.0};
        const std::vector<double> base{1.0, 2.0, 3.0, 4.0};
        assert(near(effective_rank({constant, constant}), 0.0));
        assert(near(effective_rank({constant, base}), 1.0, 1e-6));
    }

    {
        // 3 本の直交特徴（同じ分散）は実効ランク 3 になる
        const std::vector<double> a{1.0, 1.0, -1.0, -1.0};
        const std::vector<double> b{1.0, -1.0, 1.0, -1.0};
        const std::vector<double> c{1.0, -1.0, -1.0, 1.0};
        assert(near(effective_rank({a, b, c}), 3.0, 1e-6));
    }

    {
        // 不正な入力（チャンネル 0 本、サンプル 1 つ）は 0 を返す
        assert(near(effective_rank({}), 0.0));
        assert(near(effective_rank({{1.0}, {2.0}}), 0.0));
    }

    {
        // 入出力が同じ幅なら残差接続あり。expand と project の合計をそのまま足す
        const GhostBottleneckSpec spec{
            .in_channels = 16, .mid_channels = 32, .out_channels = 16, .ratio = 2, .cheap_kernel = 3};
        assert(!ghost_bottleneck_spec_error(spec).has_value());
        const GhostBottleneckCost cost = ghost_bottleneck_cost(spec);
        assert(cost.residual);
        // expand: intrinsic 16, ghost 16、project: intrinsic 8, ghost 8
        assert(cost.expand.intrinsic_channels == 16);
        assert(cost.expand.ghost_channels == 16);
        assert(cost.project.intrinsic_channels == 8);
        assert(cost.project.ghost_channels == 8);
        assert(cost.total_params == 16 * 16 + 16 * 9 + 32 * 8 + 8 * 9);
        assert(cost.total_macs == cost.total_params * 81);
    }

    {
        // 入出力の幅が違えば残差接続は無い
        const GhostBottleneckSpec spec{
            .in_channels = 16, .mid_channels = 24, .out_channels = 20, .ratio = 4, .cheap_kernel = 5};
        const GhostBottleneckCost cost = ghost_bottleneck_cost(spec);
        assert(!cost.residual);
        assert(cost.expand.intrinsic_channels == 6);
        assert(cost.project.intrinsic_channels == 5);
        assert(cost.total_params == cost.expand.primary_params + cost.expand.cheap_params +
                                        cost.project.primary_params + cost.project.cheap_params);
    }

    {
        // 不正な形状（mid_channels が 0、ratio 5、cheap_kernel 7）は理由つきで弾く
        const GhostBottleneckSpec zero_mid{.in_channels = 8, .mid_channels = 0, .out_channels = 8};
        assert(ghost_bottleneck_spec_error(zero_mid).has_value());
        const GhostBottleneckSpec bad_ratio{.in_channels = 8, .mid_channels = 8, .out_channels = 8, .ratio = 5};
        assert(ghost_bottleneck_spec_error(bad_ratio).has_value());
        const GhostBottleneckSpec bad_kernel{.in_channels = 8, .mid_channels = 8, .out_channels = 8, .cheap_kernel = 7};
        assert(ghost_bottleneck_spec_error(bad_kernel).has_value());
        bool thrown = false;
        try {
            (void)ghost_bottleneck_cost(bad_ratio);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    {
        // 前段の出力と次段の入力が一致する連結は通り、残差の有無は段ごとに決まる
        const BoardGhostChainSpec chain{
            .stem_channels = 32,
            .board_size = 9,
            .stride = 1,
            .stages =
                {
                    GhostBottleneckSpec{.in_channels = 32, .mid_channels = 64, .out_channels = 32},
                    GhostBottleneckSpec{.in_channels = 32, .mid_channels = 64, .out_channels = 48},
                },
        };
        assert(!board_ghost_chain_spec_error(chain).has_value());
    }

    {
        // 段の出力と次段の入力が食い違えば、その段番号つきで弾く
        const BoardGhostChainSpec chain{
            .stem_channels = 32,
            .stages =
                {
                    GhostBottleneckSpec{.in_channels = 32, .mid_channels = 64, .out_channels = 32},
                    GhostBottleneckSpec{.in_channels = 24, .mid_channels = 64, .out_channels = 24},
                },
        };
        const auto error = board_ghost_chain_spec_error(chain);
        assert(error.has_value());
        assert(error->find("stage 1") != std::string::npos);
    }

    {
        // stem の出力と先頭段の入力が食い違えば弾く
        const BoardGhostChainSpec chain{
            .stem_channels = 16,
            .stages = {GhostBottleneckSpec{.in_channels = 32, .mid_channels = 64, .out_channels = 32}},
        };
        const auto error = board_ghost_chain_spec_error(chain);
        assert(error.has_value());
        assert(error->find("stage 0") != std::string::npos);
    }

    {
        // 9x9 以外の盤面（downsample 相当の 5x5 や 3x3）は弾く
        const GhostBottleneckSpec block{.in_channels = 32, .mid_channels = 32, .out_channels = 32};
        const BoardGhostChainSpec board5{.stem_channels = 32, .board_size = 5, .stages = {block}};
        assert(board_ghost_chain_spec_error(board5).has_value());
        const BoardGhostChainSpec board3{.stem_channels = 32, .board_size = 3, .stages = {block}};
        assert(board_ghost_chain_spec_error(board3).has_value());
    }

    {
        // stride 2 以上（downsample あり）は弾く
        const GhostBottleneckSpec block{.in_channels = 32, .mid_channels = 32, .out_channels = 32};
        const BoardGhostChainSpec strided{.stem_channels = 32, .stride = 2, .stages = {block}};
        assert(board_ghost_chain_spec_error(strided).has_value());
    }

    {
        // 段が 0 本、stem が 0 チャンネル、段の個別違反（ratio 5）はそれぞれ弾く
        const BoardGhostChainSpec empty{.stem_channels = 32, .stages = {}};
        assert(board_ghost_chain_spec_error(empty).has_value());
        const BoardGhostChainSpec zero_stem{
            .stem_channels = 0,
            .stages = {GhostBottleneckSpec{.in_channels = 0, .mid_channels = 8, .out_channels = 8}},
        };
        assert(board_ghost_chain_spec_error(zero_stem).has_value());
        const BoardGhostChainSpec bad_block{
            .stem_channels = 8,
            .stages = {GhostBottleneckSpec{.in_channels = 8, .mid_channels = 8, .out_channels = 8, .ratio = 5}},
        };
        const auto error = board_ghost_chain_spec_error(bad_block);
        assert(error.has_value());
        assert(error->find("stage 0") != std::string::npos);
    }

    {
        // ratio 2: intrinsic 8 本、ghost 8 本。ghost g は intrinsic g から作る（Issue #401）
        const GhostModuleSpec spec{.in_channels = 32, .out_channels = 16, .ratio = 2, .cheap_kernel = 3};
        const std::vector<GhostFeatureSlot> slots = ghost_feature_plan(spec);
        assert(slots.size() == spec.out_channels);
        for (std::uint32_t i = 0; i < 8; ++i) {
            assert(slots[i].kind == GhostFeatureKind::Intrinsic);
            assert(slots[i].source_intrinsic == i);
            assert(slots[i].ghost_ordinal == 0);
        }
        for (std::uint32_t g = 0; g < 8; ++g) {
            const GhostFeatureSlot& slot = slots[8 + g];
            assert(slot.kind == GhostFeatureKind::Ghost);
            assert(slot.ghost_ordinal == g);
            assert(slot.source_intrinsic == g);
        }
    }

    {
        // ratio 3, out 10: intrinsic 4 本、ghost 6 本。intrinsic 1 本から ghost 2 本まで（Issue #401）
        const GhostModuleSpec spec{.in_channels = 8, .out_channels = 10, .ratio = 3, .cheap_kernel = 5};
        const std::vector<GhostFeatureSlot> slots = ghost_feature_plan(spec);
        const std::vector<std::uint32_t> expected_sources{0, 0, 1, 1, 2, 2};
        for (std::uint32_t g = 0; g < 6; ++g) {
            assert(slots[4 + g].kind == GhostFeatureKind::Ghost);
            assert(slots[4 + g].source_intrinsic == expected_sources[g]);
        }
    }

    {
        // ratio 4, out 7: intrinsic 2 本、ghost 5 本。ratio - 1 = 3 本を超えて割り当てない（Issue #401）
        const GhostModuleSpec spec{.in_channels = 8, .out_channels = 7, .ratio = 4, .cheap_kernel = 3};
        const std::vector<GhostFeatureSlot> slots = ghost_feature_plan(spec);
        assert(slots.size() == 7);
        assert(slots[0].kind == GhostFeatureKind::Intrinsic);
        assert(slots[1].kind == GhostFeatureKind::Intrinsic);
        assert(slots[2].source_intrinsic == 0);
        assert(slots[4].source_intrinsic == 0);
        assert(slots[5].source_intrinsic == 1);
        assert(slots[6].source_intrinsic == 1);
    }

    // 全組み合わせで、本数・番号の範囲・ghost の割り当て上限（ratio - 1）を確かめる（Issue #401）
    for (const std::uint32_t ratio : {1u, 2u, 3u, 4u}) {
        for (const std::uint32_t kernel : {3u, 5u}) {
            for (std::uint32_t out = 1; out <= 33; ++out) {
                const GhostModuleSpec spec{
                    .in_channels = 16, .out_channels = out, .ratio = ratio, .cheap_kernel = kernel};
                const GhostModuleCost cost = ghost_module_cost(spec);
                const std::vector<GhostFeatureSlot> slots = ghost_feature_plan(spec);
                assert(slots.size() == out);

                std::vector<std::uint32_t> ghosts_per_intrinsic(cost.intrinsic_channels, 0);
                std::uint32_t intrinsic_count = 0;
                std::uint32_t ghost_count = 0;
                for (std::size_t n = 0; n < slots.size(); ++n) {
                    const GhostFeatureSlot& slot = slots[n];
                    if (slot.kind == GhostFeatureKind::Intrinsic) {
                        // 先頭から intrinsic が並び、番号は出現順と一致する（#401）
                        assert(n < cost.intrinsic_channels);
                        assert(slot.source_intrinsic == n);
                        ++intrinsic_count;
                    } else {
                        assert(n >= cost.intrinsic_channels);
                        assert(slot.ghost_ordinal == ghost_count);
                        assert(slot.source_intrinsic < cost.intrinsic_channels);
                        ++ghosts_per_intrinsic[slot.source_intrinsic];
                        ++ghost_count;
                    }
                }
                assert(intrinsic_count == cost.intrinsic_channels);
                assert(ghost_count == cost.ghost_channels);
                for (const std::uint32_t count : ghosts_per_intrinsic) {
                    assert(count <= ratio - 1);
                }
            }
        }
    }

    {
        // 形状が違反なら例外を投げる（Issue #401）
        bool thrown = false;
        try {
            static_cast<void>(ghost_feature_plan(GhostModuleSpec{.in_channels = 4, .out_channels = 4, .ratio = 9}));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    {
        // ratio 1 は ghost を作らない。単位行列の primary は入力をそのまま返す。
        const GhostModuleSpec spec{.in_channels = 2, .out_channels = 2, .ratio = 1, .cheap_kernel = 3};
        const GhostModuleWeights weights{.primary = {1.0f, 0.0f, 0.0f, 1.0f}, .cheap = {}};
        std::vector<float> input(2 * 81);
        for (std::size_t i = 0; i < input.size(); ++i) {
            input[i] = static_cast<float>(i % 7) - 3.0f;
        }
        assert(ghost_module_forward(spec, weights, input, false) == input);
    }

    {
        // 全 1 の入力と全 1 の 3x3 cheap（ゼロ詰め）は、角 4・辺 6・中央 9 になる。
        const GhostModuleSpec spec{.in_channels = 1, .out_channels = 2, .ratio = 2, .cheap_kernel = 3};
        const GhostModuleWeights weights{.primary = {1.0f}, .cheap = std::vector<float>(9, 1.0f)};
        const std::vector<float> input(81, 1.0f);
        const std::vector<float> output = ghost_module_forward(spec, weights, input, false);
        assert(output.size() == 2 * 81);
        assert(output[0] == 1.0f && output[80] == 1.0f);
        assert(output[81 + 0] == 4.0f);
        assert(output[81 + 1] == 6.0f);
        assert(output[81 + 4 * 9 + 4] == 9.0f);
    }

    {
        // 5x5 cheap も同じ入力で、角 9・辺中央 15・中央 25 になる。
        const GhostModuleSpec spec{.in_channels = 1, .out_channels = 2, .ratio = 2, .cheap_kernel = 5};
        const GhostModuleWeights weights{.primary = {1.0f}, .cheap = std::vector<float>(25, 1.0f)};
        const std::vector<float> output = ghost_module_forward(spec, weights, std::vector<float>(81, 1.0f), false);
        assert(output[81 + 0] == 9.0f);
        assert(output[81 + 4] == 15.0f);
        assert(output[81 + 4 * 9 + 4] == 25.0f);
    }

    {
        // ghost g は intrinsic (g / (ratio - 1)) を写す。ratio 4 で out 8 なら intrinsic 2、ghost 6（#401）。
        const GhostModuleSpec spec{.in_channels = 1, .out_channels = 8, .ratio = 4, .cheap_kernel = 3};
        std::vector<float> cheap(6 * 9, 0.0f);
        for (std::size_t g = 0; g < 6; ++g) {
            cheap[g * 9 + 4] = 1.0f; // 中心だけ 1 の恒等 cheap op
        }
        const GhostModuleWeights weights{.primary = {1.0f, 2.0f}, .cheap = cheap};
        const std::vector<float> output = ghost_module_forward(spec, weights, std::vector<float>(81, 3.0f), false);
        assert(output[0 * 81 + 40] == 3.0f);
        assert(output[1 * 81 + 40] == 6.0f);
        for (std::size_t g = 0; g < 6; ++g) {
            const float expected = (g / 3 == 0) ? 3.0f : 6.0f;
            assert(output[(2 + g) * 81 + 40] == expected);
        }
    }

    {
        // intrinsic_only は ghost の位置をゼロにし、intrinsic 部分は full と一致する。
        const GhostModuleSpec spec{.in_channels = 1, .out_channels = 4, .ratio = 2, .cheap_kernel = 3};
        const GhostModuleWeights weights{.primary = {1.0f, 2.0f}, .cheap = std::vector<float>(18, 1.0f)};
        const std::vector<float> input(81, 1.0f);
        const std::vector<float> full = ghost_module_forward(spec, weights, input, false);
        const std::vector<float> intrinsic = ghost_module_forward(spec, weights, input, true);
        assert(intrinsic.size() == full.size());
        for (std::size_t i = 0; i < 2 * 81; ++i) {
            assert(intrinsic[i] == full[i]);
        }
        for (std::size_t i = 2 * 81; i < 4 * 81; ++i) {
            assert(intrinsic[i] == 0.0f);
        }
    }

    {
        // 重みや入力の長さが形状と合わない場合は std::invalid_argument を投げる。
        const GhostModuleSpec spec{.in_channels = 1, .out_channels = 2, .ratio = 2, .cheap_kernel = 3};
        const GhostModuleWeights good{.primary = {1.0f}, .cheap = std::vector<float>(9, 1.0f)};
        const GhostModuleWeights bad_primary{.primary = {1.0f, 2.0f}, .cheap = std::vector<float>(9, 1.0f)};
        const GhostModuleWeights bad_cheap{.primary = {1.0f}, .cheap = std::vector<float>(8, 1.0f)};
        const std::vector<float> input(81, 1.0f);
        const std::vector<float> short_input(80, 1.0f);
        int thrown = 0;
        for (const auto& [w, in] :
             {std::pair{bad_primary, input}, std::pair{bad_cheap, input}, std::pair{good, short_input}}) {
            try {
                static_cast<void>(ghost_module_forward(spec, w, in, false));
            } catch (const std::invalid_argument&) {
                ++thrown;
            }
        }
        assert(thrown == 3);
    }

    {
        // バイアスと ReLU: 負の primary 出力は 0 になり、ghost はバイアスを足した後に ReLU を掛ける（#401）
        const GhostModuleSpec spec{.in_channels = 1, .out_channels = 2, .ratio = 2, .cheap_kernel = 3};
        const GhostModuleWeights weights{
            .primary = {-1.0f}, .cheap = std::vector<float>(9, 1.0f), .primary_bias = {0.5f}, .cheap_bias = {2.0f}};
        const std::vector<float> output =
            ghost_module_forward(spec, weights, std::vector<float>(81, 1.0f), false, true);
        assert(output[0] == 0.0f);
        assert(output[81 + 40] == 2.0f);
    }

    return 0;
}
