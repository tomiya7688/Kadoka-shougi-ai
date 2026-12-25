#include "kadoka/training/linear_sgd_adapter.hpp"

#include "kadoka/training/reference_trainer.hpp"
#include "kadoka/training/trainer.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace kadoka::shogi::training {
namespace {

// {
//   責務: [kDatasetVersion: 本アダプタが扱う dataset の版の識別子],
//   補足: [checkpoint の dataset_version に入れる。#43 で dataset 版の管理方式が決まるまでの値]
// }
constexpr std::string_view kDatasetVersion = "kadoka.shogi_adapter.v1"; // #43 仮の値

// {
//   責務: [parse_number: 10進数の文字列を有限の実数へ変換する],
//   引数: [text: 変換する文字列（前後に空白を含めない）],
//   戻り値: [変換した有限の実数],
//   エラー: [空・数値として読めない・有限でない場合は invalid_argument]
// }
double parse_number(std::string_view text) {
    double value = 0.0;
    const char* const first = text.data();
    const char* const last = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(first, last, value);
    if (ec != std::errc{} || ptr != last || !std::isfinite(value)) {
        throw std::invalid_argument("feature or target must be a finite decimal number");
    }
    return value;
}

// {
//   責務: [parse_features: カンマ区切りの入力文字列を特徴量の列へ変換する],
//   引数: [input: 入力文字列（例: "0.5,1.25,-2"）],
//   戻り値: [特徴量の列（要素は1つ以上）],
//   エラー: [空の要素や数値として読めない要素は invalid_argument]
// }
std::vector<double> parse_features(std::string_view input) {
    std::vector<double> features;
    std::size_t start = 0;
    while (true) {
        const std::size_t comma = input.find(',', start);
        const std::size_t length = comma == std::string_view::npos ? std::string_view::npos : comma - start;
        features.push_back(parse_number(input.substr(start, length)));
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return features;
}

// {
//   責務: [parse_examples: 共通 I/F の入力を LinearSgdTrainer の学習データへ変換する],
//   引数: [examples: 入力文字列と目標値の組の列],
//   戻り値: [特徴量と目標値の組の列],
//   エラー: [数値へ変換できない入力は invalid_argument]
// }
std::vector<kadoka::training::TrainingExample> parse_examples(std::span<const TrainingExample> examples) {
    std::vector<kadoka::training::TrainingExample> parsed;
    parsed.reserve(examples.size());
    for (const TrainingExample& example : examples) {
        parsed.push_back(kadoka::training::TrainingExample{
            parse_features(example.input),
            parse_number(example.target),
        });
    }
    return parsed;
}

// {
//   責務: [require_feature_count: 全件の特徴量の数が一致することを確かめる],
//   引数: [examples: 変換済みの学習データ] [expected: 期待する特徴量の数],
//   エラー: [一致しない件があれば invalid_argument]
// }
void require_feature_count(const std::vector<kadoka::training::TrainingExample>& examples, std::size_t expected) {
    for (const auto& example : examples) {
        if (example.features.size() != expected) {
            throw std::invalid_argument("feature count must be the same for all examples");
        }
    }
}

// {
//   責務: [measure: 線形モデルの予測で件数・正解数・正解率を計算する],
//   引数: [model: 評価する学習器] [examples: 評価データ] [tolerance: 正解とみなす予測誤差の上限],
//   戻り値: [評価指標（件数0のときは正解率0）],
//   副作用: [なし]
// }
EvaluationMetrics measure(const kadoka::training::LinearSgdTrainer& model,
                          const std::vector<kadoka::training::TrainingExample>& examples, double tolerance) {
    EvaluationMetrics metrics{};
    metrics.samples = examples.size();
    for (const auto& example : examples) {
        const double prediction = model.predict(example.features);
        if (std::abs(prediction - example.target) <= tolerance) {
            ++metrics.correct;
        }
    }
    metrics.accuracy =
        metrics.samples == 0 ? 0.0 : static_cast<double>(metrics.correct) / static_cast<double>(metrics.samples);
    return metrics;
}

// {
//   責務: [escape_json: JSON の文字列に入れるため引用符と円記号をエスケープする],
//   引数: [value: 元の文字列],
//   戻り値: [エスケープ後の文字列]
// }
std::string escape_json(std::string_view value) {
    std::string escaped;
    for (const char ch : value) {
        if (ch == '"' || ch == '\\') {
            escaped += '\\';
        }
        escaped += ch;
    }
    return escaped;
}

// {
//   責務: [encode_checkpoint: 学習状態を checkpoint の文字列（JSON）へ符号化する],
//   引数: [state: LinearSgdTrainer が作った学習状態],
//   戻り値: [schema・epoch・step・識別子・指標・重み（16進数）を含む JSON 文字列],
//   副作用: [なし]
// }
std::string encode_checkpoint(const kadoka::training::CheckpointState& state) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string weights_hex;
    weights_hex.reserve(state.weights.size() * 2);
    for (const std::uint8_t byte : state.weights) {
        weights_hex += kDigits[byte >> 4];
        weights_hex += kDigits[byte & 0x0f];
    }

    std::ostringstream out;
    out << std::setprecision(17);
    out << "{\"schema\":\"kadoka.linear_sgd_checkpoint\",\"version\":1"
        << ",\"epoch\":" << state.epoch << ",\"step\":" << state.step << ",\"training_config_hash\":\""
        << escape_json(state.training_config_hash) << '"' << ",\"dataset_version\":\""
        << escape_json(state.dataset_version) << '"' << ",\"metrics\":{";
    bool first = true;
    for (const auto& [key, value] : state.metrics) {
        if (!first) {
            out << ',';
        }
        first = false;
        out << '"' << escape_json(key) << "\":" << value;
    }
    out << "},\"weights_hex\":\"" << weights_hex << "\"}";
    return out.str();
}

} // namespace

LinearSgdAdapter::LinearSgdAdapter(double learning_rate, double tolerance)
    : learning_rate_(learning_rate), tolerance_(tolerance) {
    if (!std::isfinite(learning_rate_) || learning_rate_ <= 0.0) {
        throw std::invalid_argument("learning rate must be a positive finite value");
    }
    if (!std::isfinite(tolerance_) || tolerance_ < 0.0) {
        throw std::invalid_argument("tolerance must be a non-negative finite value");
    }
}

LinearSgdAdapter::~LinearSgdAdapter() = default;

std::string LinearSgdAdapter::id() const {
    return "kadoka.linear_sgd.v1";
}

TrainingResult LinearSgdAdapter::train(std::span<const TrainingExample> training,
                                       std::span<const TrainingExample> validation, const TrainingConfig& config,
                                       const TrainerCallbacks& callbacks) {
    // 設定の検査（epochs・checkpoint 間隔が 0 なら拒否される）。
    const std::string config_json = serialize_training_config(config);
    if (training.empty()) {
        throw std::invalid_argument("training dataset must not be empty");
    }

    const std::vector<kadoka::training::TrainingExample> train_data = parse_examples(training);
    const std::size_t feature_count = train_data.front().features.size();
    if (feature_count == 0) {
        throw std::invalid_argument("feature count must be greater than zero");
    }
    require_feature_count(train_data, feature_count);
    const std::vector<kadoka::training::TrainingExample> valid_data = parse_examples(validation);
    require_feature_count(valid_data, feature_count);

    model_ = std::make_unique<kadoka::training::LinearSgdTrainer>(kadoka::training::ReferenceTrainerConfig{
        feature_count,
        learning_rate_,
        config.seed,
        config_json,
        std::string(kDatasetVersion),
    });
    feature_count_ = feature_count;

    TrainingResult result;
    result.history.reserve(config.epochs);
    for (std::size_t epoch = 1; epoch <= config.epochs; ++epoch) {
        const double mean_loss = model_->train_epoch(train_data);

        TrainingProgress progress{};
        progress.epoch = epoch;
        progress.training = measure(*model_, train_data, tolerance_);
        progress.validation = measure(*model_, valid_data, tolerance_);
        result.history.push_back(progress);
        if (callbacks.on_progress) {
            callbacks.on_progress(progress);
        }

        // 間隔の倍数の epoch と、最後の epoch でチェックポイントを渡す。
        if (epoch % config.checkpoint_interval_epochs == 0 || epoch == config.epochs) {
            const kadoka::training::CheckpointState state = model_->save_state({{"loss", mean_loss}});
            const TrainerCheckpoint checkpoint{id(), epoch, encode_checkpoint(state)};
            if (callbacks.on_checkpoint) {
                callbacks.on_checkpoint(checkpoint);
            }
        }
    }
    return result;
}

EvaluationMetrics LinearSgdAdapter::evaluate(std::span<const TrainingExample> examples) const {
    if (!model_) {
        throw std::runtime_error("LinearSgdAdapter: evaluate must be called after train");
    }
    const std::vector<kadoka::training::TrainingExample> parsed = parse_examples(examples);
    require_feature_count(parsed, feature_count_);
    return measure(*model_, parsed, tolerance_);
}

} // namespace kadoka::shogi::training
