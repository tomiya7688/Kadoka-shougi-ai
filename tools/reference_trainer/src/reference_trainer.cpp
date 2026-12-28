#include "kadoka/training/reference_trainer.hpp"

#include <bit>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::training {
namespace {

constexpr std::size_t kBytesPerDouble = 8;

// {
//   責務: [is_finite_value: 値が有限かを確かめる],
//   引数: [value: 確かめる値],
//   戻り値: [finite: NaNと無限大でなければ true]
// }
bool is_finite_value(double value) {
    return std::isfinite(value);
}

// {
//   責務: [append_double: 倍精度値を8バイトのリトルエンディアンとして末尾へ書く],
//   引数: [bytes: 書き込み先], [value: 書く値]
//   戻り値: []
// }
void append_double(std::vector<std::uint8_t>& bytes, double value) {
    const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
    // 処理系に依らず同じ並びになるよう、下位バイトから順に書く。
    for (std::size_t index = 0; index < kBytesPerDouble; ++index) {
        bytes.push_back(static_cast<std::uint8_t>((bits >> (8 * index)) & 0xFFU));
    }
}

// {
//   責務: [read_double: 8バイトのリトルエンディアンから倍精度値を読む],
//   引数: [bytes: 読み取り元], [offset: 読み始める位置（更新される）]
//   戻り値: [value: 読んだ値],
//   エラー: [残りのバイトが足りない場合はruntime_error]
// }
double read_double(const std::vector<std::uint8_t>& bytes, std::size_t& offset) {
    if (offset + kBytesPerDouble > bytes.size()) {
        throw std::runtime_error("reference trainer weights are truncated");
    }
    std::uint64_t bits = 0;
    for (std::size_t index = 0; index < kBytesPerDouble; ++index) {
        bits |= static_cast<std::uint64_t>(bytes[offset + index]) << (8 * index);
    }
    offset += kBytesPerDouble;
    return std::bit_cast<double>(bits);
}

// {
//   責務: [validate_config: 学習設定が学習に使える値かを検査する],
//   引数: [config: 検査する設定],
//   戻り値: [],
//   エラー: [特徴量の数が0、学習率が正の有限値でない、設定の識別子が空の場合はinvalid_argument]
// }
void validate_config(const ReferenceTrainerConfig& config) {
    if (config.feature_count == 0) {
        throw std::invalid_argument("reference trainer needs at least one feature");
    }
    if (!is_finite_value(config.learning_rate) || config.learning_rate <= 0.0) {
        throw std::invalid_argument("reference trainer learning_rate must be a positive finite value");
    }
    if (config.config_hash.empty()) {
        throw std::invalid_argument("reference trainer config_hash must not be empty");
    }
}

// {
//   責務: [validate_example: 学習1件が設定と一致し、有限値だけかを検査する],
//   引数: [example: 検査する学習データ], [feature_count: 期待する特徴量の数]
//   戻り値: [],
//   エラー: [特徴量の数が一致しない、値が有限でない場合はinvalid_argument]
// }
void validate_example(const TrainingExample& example, std::size_t feature_count) {
    if (example.features.size() != feature_count) {
        throw std::invalid_argument("training example feature count does not match the trainer");
    }
    if (!is_finite_value(example.target)) {
        throw std::invalid_argument("training example target must be finite");
    }
    for (double value : example.features) {
        if (!is_finite_value(value)) {
            throw std::invalid_argument("training example feature must be finite");
        }
    }
}

} // namespace

LinearSgdTrainer::LinearSgdTrainer(ReferenceTrainerConfig config)
    : config_(std::move(config)), weights_(config_.feature_count, 0.0), rng_(config_.seed) {
    validate_config(config_);
}

double LinearSgdTrainer::train_epoch(const std::vector<TrainingExample>& data) {
    if (data.empty()) {
        throw std::invalid_argument("reference trainer needs at least one training example");
    }
    for (const TrainingExample& example : data) {
        validate_example(example, config_.feature_count);
    }

    // 入力順は乱数で並べ替える。標準の shuffle は処理系ごとに結果が変わるため、自前で行う。
    std::vector<std::size_t> order(data.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        order[index] = index;
    }
    for (std::size_t index = order.size() - 1; index > 0; --index) {
        const std::size_t other = static_cast<std::size_t>(rng_() % (index + 1));
        std::swap(order[index], order[other]);
    }

    double loss_sum = 0.0;
    for (std::size_t position : order) {
        const TrainingExample& example = data[position];
        // 予測と誤差を求め、二乗誤差の勾配に沿って1件分だけ更新する。
        double prediction = bias_;
        for (std::size_t feature = 0; feature < weights_.size(); ++feature) {
            prediction += weights_[feature] * example.features[feature];
        }
        const double error = prediction - example.target;
        loss_sum += error * error;

        const double scale = config_.learning_rate * error;
        for (std::size_t feature = 0; feature < weights_.size(); ++feature) {
            weights_[feature] -= scale * example.features[feature];
        }
        bias_ -= scale;
        ++step_;
    }

    const double mean_loss = loss_sum / static_cast<double>(data.size());
    if (!is_finite_value(mean_loss) || !is_finite_value(bias_)) {
        throw std::runtime_error("reference trainer diverged; lower the learning_rate");
    }
    for (double weight : weights_) {
        if (!is_finite_value(weight)) {
            throw std::runtime_error("reference trainer diverged; lower the learning_rate");
        }
    }
    ++epoch_;
    return mean_loss;
}

double LinearSgdTrainer::predict(const std::vector<double>& features) const {
    if (features.size() != weights_.size()) {
        throw std::invalid_argument("prediction feature count does not match the trainer");
    }
    double prediction = bias_;
    for (std::size_t feature = 0; feature < weights_.size(); ++feature) {
        prediction += weights_[feature] * features[feature];
    }
    return prediction;
}

CheckpointState LinearSgdTrainer::save_state(const std::map<std::string, double>& metrics) const {
    CheckpointState state;
    state.epoch = epoch_;
    state.step = step_;

    // 重みの並びは「切片、重み0、重み1…」とする。
    append_double(state.weights, bias_);
    for (double weight : weights_) {
        append_double(state.weights, weight);
    }

    // 乱数の状態は、標準の文字列表現にして残す。復元時に同じ並びを続けられる。
    std::ostringstream rng_text;
    rng_text << rng_;
    const std::string text = rng_text.str();
    state.rng_state.assign(text.begin(), text.end());

    state.training_config_hash = config_.config_hash;
    state.dataset_version = config_.dataset_version;
    state.metrics = metrics;
    return state;
}

void LinearSgdTrainer::restore_state(const CheckpointState& state) {
    if (state.training_config_hash != config_.config_hash) {
        throw std::runtime_error("reference trainer checkpoint config_hash does not match");
    }
    if (state.weights.size() != (weights_.size() + 1) * kBytesPerDouble) {
        throw std::runtime_error("reference trainer checkpoint weights have the wrong size");
    }

    std::size_t offset = 0;
    const double bias = read_double(state.weights, offset);
    std::vector<double> weights(weights_.size());
    for (double& weight : weights) {
        weight = read_double(state.weights, offset);
    }
    for (double value : weights) {
        if (!is_finite_value(value)) {
            throw std::runtime_error("reference trainer checkpoint weight is not finite");
        }
    }
    if (!is_finite_value(bias)) {
        throw std::runtime_error("reference trainer checkpoint bias is not finite");
    }

    std::mt19937_64 rng;
    std::istringstream rng_text(std::string(state.rng_state.begin(), state.rng_state.end()));
    rng_text >> rng;
    if (rng_text.fail()) {
        throw std::runtime_error("reference trainer checkpoint rng state is malformed");
    }

    // 検査が全て通ってから状態を置き換える。途中で失敗しても、元の状態は変わらない。
    weights_ = std::move(weights);
    bias_ = bias;
    epoch_ = state.epoch;
    step_ = state.step;
    rng_ = rng;
}

std::uint64_t LinearSgdTrainer::epoch() const noexcept {
    return epoch_;
}

std::uint64_t LinearSgdTrainer::step() const noexcept {
    return step_;
}

const std::vector<double>& LinearSgdTrainer::weights() const noexcept {
    return weights_;
}

double LinearSgdTrainer::bias() const noexcept {
    return bias_;
}

} // namespace kadoka::training
