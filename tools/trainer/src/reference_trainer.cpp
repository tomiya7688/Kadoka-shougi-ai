#include "kadoka/training/trainer.hpp"

#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace kadoka::shogi::training {
namespace {

// {
//   責務: [validate_config: 学習設定の epochs と checkpoint_interval_epochs が 0 でないことを確かめる],
//   引数: [config: 検査する学習設定],
//   エラー: [0 のときは std::invalid_argument]
// }
void validate_config(const TrainingConfig& config) {
    if (config.epochs == 0) {
        throw std::invalid_argument("training epochs must be greater than zero");
    }
    if (config.checkpoint_interval_epochs == 0) {
        throw std::invalid_argument("checkpoint interval must be greater than zero");
    }
}

// {
//   責務: [validate_examples: 各データの入力と正解が空でないことを確かめる],
//   引数: [examples: 検査するデータ],
//   エラー: [空の入力または正解があるときは std::invalid_argument]
// }
void validate_examples(std::span<const TrainingExample> examples) {
    for (const TrainingExample& example : examples) {
        if (example.input.empty() || example.target.empty()) {
            throw std::invalid_argument("training example input and target must not be empty");
        }
    }
}

// {
//   責務: [escape_json: JSON の文字列の中で必要な文字（引用符・バックスラッシュ・制御文字）を逃がす],
//   引数: [value: 逃がす前の文字列],
//   戻り値: [JSON の文字列の中に置ける文字列]
// }
std::string escape_json(std::string_view value) {
    std::string escaped;
    for (const unsigned char ch : value) {
        switch (ch) {
        case '"': escaped += "\\\""; break;
        case '\\': escaped += "\\\\"; break;
        case '\n': escaped += "\\n"; break;
        case '\r': escaped += "\\r"; break;
        case '\t': escaped += "\\t"; break;
        default:
            if (ch < 0x20) {
                constexpr char digits[] = "0123456789abcdef";
                escaped += "\\u00";
                escaped += digits[ch >> 4];
                escaped += digits[ch & 0x0f];
            } else {
                escaped += static_cast<char>(ch);
            }
        }
    }
    return escaped;
}

} // namespace

// {
//   責務: [serialize_training_config: 学習設定を安定したJSON風の文字列にする],
//   引数: [config: 学習設定（0の項目は拒否）],
//   戻り値: [kadoka.training_config の版1の文字列],
//   エラー: [不正な設定は std::invalid_argument]
// }
std::string serialize_training_config(const TrainingConfig& config) {
    validate_config(config);
    std::ostringstream out;
    out << "{\"schema\":\"kadoka.training_config\",\"version\":1,\"seed\":"
        << config.seed << ",\"epochs\":" << config.epochs
        << ",\"checkpoint_interval_epochs\":"
        << config.checkpoint_interval_epochs << '}';
    return out.str();
}

// {
//   責務: [ReferenceTrainer::id: 参照実装のIDを返す],
//   戻り値: [kadoka.reference_memorizer.v1]
// }
std::string ReferenceTrainer::id() const {
    return "kadoka.reference_memorizer.v1";
}

// {
//   責務: [ReferenceTrainer::train: 訓練データの正解の出現数を epoch ごとに積み、進捗とチェックポイントを hook へ渡す],
//   引数: [training: 訓練データ] [validation: 検証データ] [config: 学習設定] [callbacks: 任意のhook],
//   処理: [1: 設定と入力を検査する] [2: epoch ごとに出現数を積み、訓練・検証を評価する] [3: 進捗を渡し、間隔の倍数と最終epochでチェックポイントを渡す],
//   戻り値: [epochごとの進捗の履歴],
//   エラー: [不正な設定・入力・空の訓練データは std::invalid_argument]
// }
TrainingResult ReferenceTrainer::train(
    std::span<const TrainingExample> training,
    std::span<const TrainingExample> validation,
    const TrainingConfig& config,
    const TrainerCallbacks& callbacks) {
    validate_config(config);
    validate_examples(training);
    validate_examples(validation);
    if (training.empty()) {
        throw std::invalid_argument("training dataset must not be empty");
    }

    counts_.clear();
    TrainingResult result;
    result.history.reserve(config.epochs);
    for (std::size_t epoch = 1; epoch <= config.epochs; ++epoch) {
        for (const TrainingExample& example : training) {
            ++counts_[example.input][example.target];
        }

        TrainingProgress progress{
            epoch,
            evaluate(training),
            evaluate(validation),
        };
        result.history.push_back(progress);
        if (callbacks.on_progress) callbacks.on_progress(progress);

        if (callbacks.on_checkpoint
            && (epoch % config.checkpoint_interval_epochs == 0
                || epoch == config.epochs)) {
            callbacks.on_checkpoint(TrainerCheckpoint{
                id(),
                epoch,
                serialize_checkpoint(),
            });
        }
    }
    return result;
}

// {
//   責務: [ReferenceTrainer::evaluate: 覚えた正解と一致する件数から正解率を計算する（学習状態は変えない）],
//   引数: [examples: 評価するデータ],
//   戻り値: [件数・正解数・正解率（件数0のとき正解率0）],
//   エラー: [入力が不正な時は std::invalid_argument]
// }
EvaluationMetrics ReferenceTrainer::evaluate(
    std::span<const TrainingExample> examples) const {
    validate_examples(examples);
    EvaluationMetrics metrics;
    metrics.samples = examples.size();
    for (const TrainingExample& example : examples) {
        const auto input = counts_.find(example.input);
        if (input == counts_.end() || input->second.empty()) continue;

        auto best = input->second.begin();
        for (auto candidate = std::next(best); candidate != input->second.end(); ++candidate) {
            if (candidate->second > best->second) best = candidate;
        }
        if (best->first == example.target) ++metrics.correct;
    }
    if (metrics.samples != 0) {
        metrics.accuracy = static_cast<double>(metrics.correct)
            / static_cast<double>(metrics.samples);
    }
    return metrics;
}

// {
//   責務: [ReferenceTrainer::serialize_checkpoint: 入力ごとの正解の件数を checkpoint 用のJSON文字列にする],
//   戻り値: [kadoka.reference_trainer_checkpoint の版1の文字列]
// }
std::string ReferenceTrainer::serialize_checkpoint() const {
    std::ostringstream out;
    out << "{\"schema\":\"kadoka.reference_trainer_checkpoint\",\"version\":1,\"model\":{";
    bool first_input = true;
    for (const auto& [input, targets] : counts_) {
        if (!first_input) out << ',';
        first_input = false;
        out << '"' << escape_json(input) << "\":{";
        bool first_target = true;
        for (const auto& [target, count] : targets) {
            if (!first_target) out << ',';
            first_target = false;
            out << '"' << escape_json(target) << "\":" << count;
        }
        out << '}';
    }
    out << "}}";
    return out.str();
}

} // namespace kadoka::shogi::training
