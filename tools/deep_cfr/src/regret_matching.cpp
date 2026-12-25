#include "kadoka/deep_cfr/regret_matching.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::deep_cfr {

std::vector<double> regret_matching(std::span<const double> advantages, const std::vector<bool>& legal) {
    if (advantages.size() != legal.size())
        throw std::invalid_argument("regret_matching: advantages と legal の長さが一致しません");

    std::size_t legal_count = 0;
    double positive_sum = 0.0;
    for (std::size_t i = 0; i < advantages.size(); ++i) {
        if (!legal[i])
            continue;
        if (!std::isfinite(advantages[i]))
            throw std::invalid_argument("regret_matching: advantage は有限値が必要です");
        ++legal_count;
        if (advantages[i] > 0.0)
            positive_sum += advantages[i];
    }
    if (legal_count == 0)
        throw std::invalid_argument("regret_matching: 合法な行動が1つもありません");

    std::vector<double> strategy(advantages.size(), 0.0);
    for (std::size_t i = 0; i < advantages.size(); ++i) {
        if (!legal[i])
            continue;
        /* 正の総和が無い時は合法手へ一様に割り振る（CFR の既定値） */
        if (positive_sum > 0.0)
            strategy[i] = advantages[i] > 0.0 ? advantages[i] / positive_sum : 0.0;
        else
            strategy[i] = 1.0 / static_cast<double>(legal_count);
    }
    return strategy;
}

}
