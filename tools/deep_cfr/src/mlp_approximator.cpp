#include "kadoka/deep_cfr/mlp_approximator.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace kadoka::deep_cfr {

MlpApproximator::MlpApproximator(std::size_t input_dim, std::size_t hidden_dim, std::size_t output_dim,
                                 double learning_rate, std::uint64_t seed)
    : input_dim_(input_dim), hidden_dim_(hidden_dim), output_dim_(output_dim), learning_rate_(learning_rate),
      w1_(hidden_dim * input_dim, 0.0), b1_(hidden_dim, 0.0), w2_(output_dim * hidden_dim, 0.0), b2_(output_dim, 0.0),
      rng_(seed) {
    if (input_dim_ == 0 || hidden_dim_ == 0 || output_dim_ == 0)
        throw std::invalid_argument("MlpApproximator: 次元は1以上が必要です");
    if (!(learning_rate_ > 0.0) || !std::isfinite(learning_rate_))
        throw std::invalid_argument("MlpApproximator: 学習率は正の有限値が必要です");

    /* Xavier の一様分布（層の入出力の次元から上限を決める） */
    const double limit1 = std::sqrt(6.0 / static_cast<double>(input_dim_ + hidden_dim_));
    const double limit2 = std::sqrt(6.0 / static_cast<double>(hidden_dim_ + output_dim_));
    std::uniform_real_distribution<double> dist1(-limit1, limit1);
    std::uniform_real_distribution<double> dist2(-limit2, limit2);
    for (double& w : w1_)
        w = dist1(rng_);
    for (double& w : w2_)
        w = dist2(rng_);
}

std::vector<double> MlpApproximator::forward(std::span<const double> features, std::vector<double>& hidden) const {
    /* 隠れ層: ReLU(W1 x + b1) */
    hidden.assign(hidden_dim_, 0.0);
    for (std::size_t j = 0; j < hidden_dim_; ++j) {
        double sum = b1_[j];
        for (std::size_t i = 0; i < input_dim_; ++i)
            sum += w1_[j * input_dim_ + i] * features[i];
        hidden[j] = sum > 0.0 ? sum : 0.0;
    }
    /* 出力層: W2 h + b2（線形） */
    std::vector<double> output(output_dim_, 0.0);
    for (std::size_t k = 0; k < output_dim_; ++k) {
        double sum = b2_[k];
        for (std::size_t j = 0; j < hidden_dim_; ++j)
            sum += w2_[k * hidden_dim_ + j] * hidden[j];
        output[k] = sum;
    }
    return output;
}

std::vector<double> MlpApproximator::predict(std::span<const double> features) const {
    if (features.size() != input_dim_)
        throw std::invalid_argument("MlpApproximator::predict: 入力の長さが入力次元と一致しません");
    for (double x : features) {
        if (!std::isfinite(x))
            throw std::invalid_argument("MlpApproximator::predict: 入力は有限値が必要です");
    }
    std::vector<double> hidden;
    return forward(features, hidden);
}

double MlpApproximator::train(std::span<const TrainingSample> batch, std::size_t epochs) {
    if (batch.empty())
        throw std::invalid_argument("MlpApproximator::train: 学習データが空です");
    if (epochs == 0)
        throw std::invalid_argument("MlpApproximator::train: epochs は1以上が必要です");

    double weight_total = 0.0;
    for (const TrainingSample& s : batch) {
        if (s.features.size() != input_dim_ || s.target.size() != output_dim_)
            throw std::invalid_argument("MlpApproximator::train: サンプルの次元が一致しません");
        if (!(s.weight >= 0.0) || !std::isfinite(s.weight))
            throw std::invalid_argument("MlpApproximator::train: 重みは0以上の有限値が必要です");
        weight_total += s.weight;
    }
    if (!(weight_total > 0.0))
        throw std::invalid_argument("MlpApproximator::train: 重みの合計は正が必要です");

    /* 重みを平均1に正規化してから学習率へ掛ける。線形 CFR の反復番号のように大きな重みで発散させないため */
    const double mean_weight = weight_total / static_cast<double>(batch.size());

    std::vector<std::size_t> order(batch.size());
    std::iota(order.begin(), order.end(), std::size_t{0});

    std::vector<double> hidden;
    std::vector<double> err(output_dim_, 0.0);
    std::vector<double> delta_hidden(hidden_dim_, 0.0);
    double last_loss = 0.0;

    for (std::size_t epoch = 0; epoch < epochs; ++epoch) {
        std::shuffle(order.begin(), order.end(), rng_);
        double loss_sum = 0.0;

        for (std::size_t index : order) {
            const TrainingSample& s = batch[index];
            const std::vector<double> output = forward(s.features, hidden);

            double sq_error = 0.0;
            for (std::size_t k = 0; k < output_dim_; ++k) {
                err[k] = output[k] - s.target[k];
                sq_error += err[k] * err[k];
            }
            loss_sum += s.weight * sq_error;

            const double rate = learning_rate_ * s.weight / mean_weight;
            if (rate == 0.0)
                continue;

            /* 隠れ層の誤差は更新前の W2 で求める */
            for (std::size_t j = 0; j < hidden_dim_; ++j) {
                double sum = 0.0;
                for (std::size_t k = 0; k < output_dim_; ++k)
                    sum += w2_[k * hidden_dim_ + j] * err[k];
                delta_hidden[j] = hidden[j] > 0.0 ? sum : 0.0;
            }
            /* 出力層の更新 */
            for (std::size_t k = 0; k < output_dim_; ++k) {
                for (std::size_t j = 0; j < hidden_dim_; ++j)
                    w2_[k * hidden_dim_ + j] -= rate * err[k] * hidden[j];
                b2_[k] -= rate * err[k];
            }
            /* 隠れ層の更新 */
            for (std::size_t j = 0; j < hidden_dim_; ++j) {
                for (std::size_t i = 0; i < input_dim_; ++i)
                    w1_[j * input_dim_ + i] -= rate * delta_hidden[j] * s.features[i];
                b1_[j] -= rate * delta_hidden[j];
            }
        }
        last_loss = loss_sum / weight_total;
    }
    return last_loss;
}

}
