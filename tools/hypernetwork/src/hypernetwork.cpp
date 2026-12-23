#include "kadoka/hypernetwork/hypernetwork.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::hypernetwork {

namespace {

// {
//   責務: [require_positive: 次元が1以上であることを検査する],
//   引数: [value: 検査する次元] [name: エラー文に出す名前],
//   エラー: [std::invalid_argument: 0の場合]
// }
void require_positive(std::size_t value, const char* name) {
    if (value == 0) {
        throw std::invalid_argument(std::string(name) + " must be at least 1");
    }
}

// {
//   責務: [require_finite: 値の列が全て有限値であることを検査する],
//   引数: [values: 検査する値の列] [name: エラー文に出す名前],
//   エラー: [std::invalid_argument: 有限でない値がある場合]
// }
void require_finite(std::span<const double> values, const char* name) {
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument(std::string(name) + " must contain only finite values");
        }
    }
}

} // namespace

// 処理: 入力次元と出力次元を1以上と検査し、出力×入力＋出力を計算する。
std::size_t AdapterShape::parameter_count() const {
    require_positive(input_dim, "input_dim");
    require_positive(output_dim, "output_dim");
    return output_dim * input_dim + output_dim;
}

// 処理: 形と重み・バイアスの個数を検査し、値が有限であることを確かめてから保持する。
AdapterLayer::AdapterLayer(AdapterShape shape, std::vector<double> weight, std::vector<double> bias)
    : shape_(shape), weight_(std::move(weight)), bias_(std::move(bias)) {
    require_positive(shape_.input_dim, "input_dim");
    require_positive(shape_.output_dim, "output_dim");
    if (weight_.size() != shape_.output_dim * shape_.input_dim) {
        throw std::invalid_argument("weight size must equal output_dim * input_dim");
    }
    if (bias_.size() != shape_.output_dim) {
        throw std::invalid_argument("bias size must equal output_dim");
    }
    require_finite(weight_, "weight");
    require_finite(bias_, "bias");
}

// 処理: 入力の個数と有限性を検査し、行ごとに重みと入力の内積を取ってバイアスを足す。
std::vector<double> AdapterLayer::forward(std::span<const double> input) const {
    if (input.size() != shape_.input_dim) {
        throw std::invalid_argument("input size must equal input_dim");
    }
    require_finite(input, "input");

    std::vector<double> output(shape_.output_dim, 0.0);
    for (std::size_t row = 0; row < shape_.output_dim; ++row) {
        // 行 row の重みは weight_ の連続した input_dim 個。
        const std::size_t offset = row * shape_.input_dim;
        double sum = bias_[row];
        for (std::size_t col = 0; col < shape_.input_dim; ++col) {
            sum += weight_[offset + col] * input[col];
        }
        output[row] = sum;
    }
    return output;
}

const AdapterShape& AdapterLayer::shape() const noexcept {
    return shape_;
}

const std::vector<double>& AdapterLayer::weight() const noexcept {
    return weight_;
}

const std::vector<double>& AdapterLayer::bias() const noexcept {
    return bias_;
}

// 処理: 次元を検査し、生成行列と生成バイアスの個数・有限性を確かめてから保持する。
HypernetworkGenerator::HypernetworkGenerator(AdapterShape shape, std::size_t condition_dim,
                                             std::vector<double> generator_matrix, std::vector<double> generator_bias)
    : shape_(shape), condition_dim_(condition_dim), generator_matrix_(std::move(generator_matrix)),
      generator_bias_(std::move(generator_bias)) {
    require_positive(condition_dim_, "condition_dim");
    const std::size_t parameters = shape_.parameter_count();
    if (generator_matrix_.size() != parameters * condition_dim_) {
        throw std::invalid_argument("generator_matrix size must equal parameter_count * condition_dim");
    }
    if (generator_bias_.size() != parameters) {
        throw std::invalid_argument("generator_bias size must equal parameter_count");
    }
    require_finite(generator_matrix_, "generator_matrix");
    require_finite(generator_bias_, "generator_bias");
}

// 処理: 条件を検査し、パラメータ列 = 生成行列×条件＋生成バイアス を作って、先頭を重み、残りをバイアスに分ける。
AdapterLayer HypernetworkGenerator::generate(std::span<const double> condition) const {
    if (condition.size() != condition_dim_) {
        throw std::invalid_argument("condition size must equal condition_dim");
    }
    require_finite(condition, "condition");

    const std::size_t parameters = shape_.parameter_count();
    std::vector<double> flat(parameters, 0.0);
    for (std::size_t row = 0; row < parameters; ++row) {
        // 行 row の生成行列は連続した condition_dim_ 個。
        const std::size_t offset = row * condition_dim_;
        double sum = generator_bias_[row];
        for (std::size_t col = 0; col < condition_dim_; ++col) {
            sum += generator_matrix_[offset + col] * condition[col];
        }
        flat[row] = sum;
    }

    // 先頭の出力×入力個が重み、残りの出力個がバイアス。
    const std::size_t weight_count = shape_.output_dim * shape_.input_dim;
    std::vector<double> weight(flat.begin(), flat.begin() + static_cast<std::ptrdiff_t>(weight_count));
    std::vector<double> bias(flat.begin() + static_cast<std::ptrdiff_t>(weight_count), flat.end());
    return AdapterLayer(shape_, std::move(weight), std::move(bias));
}

std::size_t HypernetworkGenerator::condition_dim() const noexcept {
    return condition_dim_;
}

const AdapterShape& HypernetworkGenerator::shape() const noexcept {
    return shape_;
}

} // namespace kadoka::hypernetwork
