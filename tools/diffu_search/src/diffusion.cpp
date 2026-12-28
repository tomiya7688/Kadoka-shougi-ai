#include "kadoka/diffu_search/diffusion.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace kadoka::diffu_search {

Schedule::Schedule(int steps) {
    if (steps < 1)
        throw std::invalid_argument("diffu_search: 拡散時刻数は1以上です");
    constexpr double kOffset = 0.008;
    const auto f = [&](int t) {
        const double angle = (static_cast<double>(t) / steps + kOffset) / (1.0 + kOffset) * std::numbers::pi / 2.0;
        return std::cos(angle) * std::cos(angle);
    };
    alpha_bar_.push_back(1.0);
    for (int t = 1; t <= steps; ++t)
        alpha_bar_.push_back(std::max(f(t) / f(0), 1e-5));
}

double uniform01(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * 0x1.0p-53;
}

int sample_index(const std::vector<double>& probability, std::mt19937_64& rng) {
    double remaining = uniform01(rng);
    for (std::size_t i = 0; i + 1 < probability.size(); ++i) {
        remaining -= probability[i];
        if (remaining < 0.0)
            return static_cast<int>(i);
    }
    return static_cast<int>(probability.size()) - 1;
}

int Schedule::corrupt(int x0, int size, int t, std::mt19937_64& rng) const {
    if (uniform01(rng) < alpha_bar(t))
        return x0;
    return static_cast<int>(uniform01(rng) * size);
}

std::vector<double> Schedule::reverse(int xt, const std::vector<double>& x0_probability, int t, int s) const {
    const int size = static_cast<int>(x0_probability.size());
    if (s < 0 || s >= t || t > steps() || xt < 0 || xt >= size) {
        throw std::invalid_argument("diffu_search: 逆過程の引数が不正です");
    }
    const double keep = alpha_bar(t) / alpha_bar(s); // s から t まで保つ確率
    const double base = alpha_bar(s);
    const double uniform = 1.0 / size;
    std::vector<double> result(static_cast<std::size_t>(size), 0.0);
    std::vector<double> posterior(static_cast<std::size_t>(size));
    for (int c = 0; c < size; ++c) {
        double total = 0.0;
        for (int j = 0; j < size; ++j) {
            const double forward = (j == xt ? keep : 0.0) + (1.0 - keep) * uniform;
            const double prior = (j == c ? base : 0.0) + (1.0 - base) * uniform;
            total += posterior[static_cast<std::size_t>(j)] = forward * prior;
        }
        // s=0 で x_t と矛盾する x0 は事後分布が定まらないので、x0 そのものに置く。
        for (int j = 0; j < size; ++j) {
            const double value = total > 0.0 ? posterior[static_cast<std::size_t>(j)] / total : (j == c ? 1.0 : 0.0);
            result[static_cast<std::size_t>(j)] += x0_probability[static_cast<std::size_t>(c)] * value;
        }
    }
    return result;
}

} // namespace kadoka::diffu_search
