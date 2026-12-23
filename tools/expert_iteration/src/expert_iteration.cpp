/*
{
  "責務": { "expert_iteration.cpp": "Expert Iteration の純粋部分（目標分布の作成、生徒の損失・勾配、logitsの更新）を実装する" },
  "補足": ["標準ライブラリのみに依存する"]
}
*/

#include "kadoka/expert_iteration/expert_iteration.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace kadoka::expert_iteration {
namespace {

// 目標分布の合計が1からずれてよい許容差（絶対値）。
constexpr double kTargetSumTolerance = 1e-6;

/*
{
  "責務": { "all_finite": "全ての値が有限（NaNと無限大を含まない）かを判定する" },
  "処理": ["各要素の有限性を調べる"],
  "引数": { "values": "検査する値の並び" },
  "戻り値": { "result": "全て有限ならtrue" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": { "なし": "判定だけを行い例外を投げない" },
  "補足": []
}
*/
[[nodiscard]] bool all_finite(std::span<const double> values) {
    return std::all_of(values.begin(), values.end(), [](const double value) { return std::isfinite(value); });
}

/*
{
  "責務": { "log_softmax": "logitsから対数確率を数値的に安定に求める" },
  "処理": ["最大値を求める", "log(sum(exp(z - max)))を求める", "z - max - それを返す"],
  "引数": { "logits": "未正規化の値（空でなく有限であること）" },
  "戻り値": { "log_probabilities": "各要素の対数確率" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": { "なし": "呼び出し側が検証済みの前提" },
  "補足": ["log(0) を避けるため、対数の形で損失を計算する"]
}
*/
[[nodiscard]] std::vector<double> log_softmax(std::span<const double> logits) {
    // 最大値を引いて指数の溢れを防ぐ
    const double max_logit = *std::max_element(logits.begin(), logits.end());
    double sum = 0.0;
    for (const double logit : logits)
        sum += std::exp(logit - max_logit);
    const double log_sum = std::log(sum);
    std::vector<double> result;
    result.reserve(logits.size());
    for (const double logit : logits)
        result.push_back(logit - max_logit - log_sum);
    return result;
}

} // namespace

std::vector<double> visits_to_target(std::span<const std::uint32_t> visits, const double temperature) {
    if (visits.empty())
        throw std::invalid_argument("expert iteration visits must not be empty");
    if (!std::isfinite(temperature) || temperature <= 0.0)
        throw std::invalid_argument("expert iteration temperature must be a positive finite value");
    const bool any_visited = std::any_of(visits.begin(), visits.end(), [](const std::uint32_t n) { return n > 0; });
    if (!any_visited)
        throw std::invalid_argument("expert iteration visits must contain at least one visit");

    // 訪問0の子は重み0（対数を取らない）。訪問のある子だけ (1/τ)·log(n) を求める。
    const double inverse_temperature = 1.0 / temperature;
    std::vector<double> log_weights(visits.size(), -std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < visits.size(); ++i) {
        if (visits[i] > 0)
            log_weights[i] = inverse_temperature * std::log(static_cast<double>(visits[i]));
    }

    // 最大値を引いてから指数に戻し、合計1に正規化する。
    const double max_log_weight = *std::max_element(log_weights.begin(), log_weights.end());
    std::vector<double> target;
    target.reserve(visits.size());
    double sum = 0.0;
    for (const double log_weight : log_weights) {
        // 訪問0の子は exp(-inf) = 0 になる
        const double weight = std::exp(log_weight - max_log_weight);
        target.push_back(weight);
        sum += weight;
    }
    for (double& probability : target)
        probability /= sum;
    return target;
}

std::vector<double> softmax(std::span<const double> logits) {
    if (logits.empty())
        throw std::invalid_argument("softmax logits must not be empty");
    if (!all_finite(logits))
        throw std::invalid_argument("softmax logits must be finite");
    std::vector<double> result = log_softmax(logits);
    for (double& value : result)
        value = std::exp(value);
    return result;
}

PolicyUpdate student_policy_update(std::span<const double> logits, std::span<const double> target) {
    if (logits.empty())
        throw std::invalid_argument("student logits must not be empty");
    if (logits.size() != target.size())
        throw std::invalid_argument("student logits and target must have the same length");
    if (!all_finite(logits))
        throw std::invalid_argument("student logits must be finite");
    for (const double probability : target) {
        if (!std::isfinite(probability) || probability < 0.0)
            throw std::invalid_argument("target must be non-negative finite values");
    }
    const double target_sum = std::accumulate(target.begin(), target.end(), 0.0);
    if (std::abs(target_sum - 1.0) > kTargetSumTolerance)
        throw std::invalid_argument("target must sum to 1");

    // 損失 = -sum(target * log p)。log p は log-softmax で求める。
    const std::vector<double> log_probabilities = log_softmax(logits);
    PolicyUpdate update;
    update.gradient.reserve(logits.size());
    double loss = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        // target が0の要素は損失に寄与しない
        if (target[i] > 0.0)
            loss -= target[i] * log_probabilities[i];
        // 交差エントロピーの logits に対する勾配は p - target
        update.gradient.push_back(std::exp(log_probabilities[i]) - target[i]);
    }
    update.loss = loss;
    return update;
}

std::vector<double> apply_gradient_step(std::span<const double> logits, std::span<const double> gradient,
                                        const double learning_rate) {
    if (logits.empty())
        throw std::invalid_argument("logits must not be empty");
    if (logits.size() != gradient.size())
        throw std::invalid_argument("logits and gradient must have the same length");
    if (!all_finite(logits) || !all_finite(gradient))
        throw std::invalid_argument("logits and gradient must be finite");
    if (!std::isfinite(learning_rate) || learning_rate <= 0.0)
        throw std::invalid_argument("learning rate must be a positive finite value");

    std::vector<double> updated;
    updated.reserve(logits.size());
    for (std::size_t i = 0; i < logits.size(); ++i)
        updated.push_back(logits[i] - learning_rate * gradient[i]);
    return updated;
}

} // namespace kadoka::expert_iteration
