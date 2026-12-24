#include "kadoka/ghost/ghost_module.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::shogi::ghost {

namespace {

constexpr std::uint64_t kBoardSquares = 9 * 9;

}

std::optional<std::string> ghost_module_spec_error(const GhostModuleSpec& spec) {
    if (spec.in_channels == 0) {
        return std::string("in_channels は 1 以上にする");
    }
    if (spec.out_channels == 0) {
        return std::string("out_channels は 1 以上にする");
    }
    if (spec.ratio < 1 || spec.ratio > 4) {
        return std::string("ratio は 1, 2, 3, 4 のいずれかにする");
    }
    if (spec.cheap_kernel != 3 && spec.cheap_kernel != 5) {
        return std::string("cheap_kernel は 3 か 5 にする");
    }
    return std::nullopt;
}

GhostModuleCost ghost_module_cost(const GhostModuleSpec& spec) {
    if (const auto error = ghost_module_spec_error(spec)) {
        throw std::invalid_argument(*error);
    }

    GhostModuleCost cost;
    cost.intrinsic_channels = (spec.out_channels + spec.ratio - 1) / spec.ratio;
    cost.ghost_channels = spec.out_channels - cost.intrinsic_channels;

    const std::uint64_t in = spec.in_channels;
    const std::uint64_t intrinsic = cost.intrinsic_channels;
    const std::uint64_t ghost = cost.ghost_channels;
    const std::uint64_t kernel = spec.cheap_kernel;
    const std::uint64_t out = spec.out_channels;

    cost.primary_params = in * intrinsic;
    cost.cheap_params = ghost * kernel * kernel;
    cost.dense_params = in * out;

    cost.primary_macs = cost.primary_params * kBoardSquares;
    cost.cheap_macs = cost.cheap_params * kBoardSquares;
    cost.dense_macs = cost.dense_params * kBoardSquares;
    return cost;
}

double ghost_utility(double full_score, double intrinsic_only_score) {
    return full_score - intrinsic_only_score;
}

double mean_abs_channel_correlation(const std::vector<std::vector<double>>& activations) {
    const std::size_t channels = activations.size();
    if (channels < 2) {
        return 0.0;
    }
    const std::size_t samples = activations.front().size();
    if (samples < 2) {
        return 0.0;
    }

    std::vector<double> mean(channels, 0.0);
    std::vector<double> norm(channels, 0.0);
    for (std::size_t c = 0; c < channels; ++c) {
        double sum = 0.0;
        for (const double v : activations[c]) {
            sum += v;
        }
        mean[c] = sum / static_cast<double>(samples);
        double sq = 0.0;
        for (const double v : activations[c]) {
            sq += (v - mean[c]) * (v - mean[c]);
        }
        norm[c] = std::sqrt(sq);
    }

    double total = 0.0;
    std::size_t pairs = 0;
    for (std::size_t i = 0; i < channels; ++i) {
        for (std::size_t j = i + 1; j < channels; ++j) {
            ++pairs;
            if (norm[i] == 0.0 || norm[j] == 0.0) {
                continue;
            }
            double cov = 0.0;
            for (std::size_t s = 0; s < samples; ++s) {
                cov += (activations[i][s] - mean[i]) * (activations[j][s] - mean[j]);
            }
            total += std::fabs(cov / (norm[i] * norm[j]));
        }
    }
    return total / static_cast<double>(pairs);
}

} // namespace kadoka::shogi::ghost
