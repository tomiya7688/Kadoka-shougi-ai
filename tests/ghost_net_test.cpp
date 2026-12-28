#undef NDEBUG
#include "kadoka/ghost/ghost_module.hpp"

#include <cassert>
#include <cmath>
#include <stdexcept>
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

    return 0;
}
