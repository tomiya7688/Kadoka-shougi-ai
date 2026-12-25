#include "kadoka/mamba/distill_target.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::mamba {

// {
//   責務: [make_policy_target: 探索評価値を温度付き softmax で割り、教師の Policy 分布にする],
//   処理: [1: 入力を検査する] [2: 最大値を引いて指数を取る] [3: 総和で割って確率にする],
//   引数: [scores_cp: 候補手ごとの評価値（センチポーン）、temperature_cp: 温度（センチポーン）],
//   戻り値: [target: 候補手ごとの教師の確率（総和 1）],
//   副作用: [なし],
//   エラー: [invalid_argument: 評価値が空・非有限、または温度が非有限・非正の時]
// }
std::vector<double> make_policy_target(std::span<const double> scores_cp, double temperature_cp) {
    if (scores_cp.empty()) {
        throw std::invalid_argument("policy target needs at least one score");
    }
    if (!std::isfinite(temperature_cp) || temperature_cp <= 0.0) {
        throw std::invalid_argument("policy target temperature must be finite and positive");
    }
    for (const double score : scores_cp) {
        if (!std::isfinite(score)) {
            throw std::invalid_argument("policy target scores must be finite");
        }
    }

    // 温度で割った値の最大を引いてから指数を取り、オーバーフローを避ける
    std::vector<double> scaled(scores_cp.size());
    for (std::size_t i = 0; i < scores_cp.size(); ++i) {
        scaled[i] = scores_cp[i] / temperature_cp;
    }
    const double top = *std::max_element(scaled.begin(), scaled.end());

    std::vector<double> target(scaled.size());
    double total = 0.0;
    for (std::size_t i = 0; i < scaled.size(); ++i) {
        target[i] = std::exp(scaled[i] - top);
        total += target[i];
    }
    // 最大の項は exp(0) = 1 なので総和は 1 以上で、0 にならない
    for (double& probability : target) {
        probability /= total;
    }
    return target;
}

} // namespace kadoka::mamba
