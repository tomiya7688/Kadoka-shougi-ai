#undef NDEBUG
#include "kadoka/ghost/ghost_module.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <stdexcept>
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
        const std::vector<double> a{1.0, -1.0, 1.0, -1.0};
        const std::vector<double> b{1.0, 1.0, -1.0, -1.0};
        const std::vector<double> c{1.0, -1.0, -1.0, 1.0};
        const std::vector<double> scaled_a{2.0, -2.0, 2.0, -2.0};
        const std::vector<double> base{1.0, 2.0, 3.0, 4.0};
        const std::vector<double> constant{3.0, 3.0, 3.0, 3.0};

        // 同一方向のチャンネルは 1 に潰れる（effective rank 1）。
        assert(near(effective_rank({base, base}), 1.0, 1e-6));
        assert(near(effective_rank({base}), 1.0, 1e-6));
        // 互いに直交し等分散の 2 本は 2、3 本は 3（独立な自由度の数）。
        assert(near(effective_rank({a, b}), 2.0, 1e-6));
        assert(near(effective_rank({a, b, c}), 3.0, 1e-6));
        // 分散が 4 倍違う直交 2 本は、分散比 0.8 : 0.2 のエントロピーの指数になる。
        const double expected = std::exp(-(0.8 * std::log(0.8) + 0.2 * std::log(0.2)));
        assert(near(effective_rank({scaled_a, b}), expected, 1e-6));
        // 異常系: チャンネル 0、サンプル 2 未満、総分散 0 は 0 を返す。
        assert(near(effective_rank({}), 0.0));
        assert(near(effective_rank({{1.0}, {2.0}}), 0.0));
        assert(near(effective_rank({constant, constant}), 0.0));
        // 一部のチャンネルだけ分散 0 の場合は、残りの分散で数える。
        assert(near(effective_rank({constant, a, b}), 2.0, 1e-6));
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
        // ghost g は intrinsic (g mod intrinsic) を写す。ratio 4 で out 8 なら intrinsic 2、ghost 6。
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
            const float expected = (g % 2 == 0) ? 3.0f : 6.0f;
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

    return 0;
}
