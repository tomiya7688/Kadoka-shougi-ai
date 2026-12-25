#include "kadoka/training/trainer.hpp"

#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace kadoka::shogi::training {
namespace {

// {
//   責務: [validate_config: 学習設定の値が学習に使える範囲かを検査する],
//   引数: [config: 検査する学習の設定],
//   エラー: [std::invalid_argument: epochs または checkpoint_interval_epochs が0]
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
//   責務: [validate_examples: 入力と正解が両方とも空でないかを1件ずつ検査する],
//   引数: [examples: 検査するデータ],
//   エラー: [std::invalid_argument: 空の入力または空の正解が1件でもある]
// }
void validate_examples(std::span<const TrainingExample> examples) {
    for (const TrainingExample& example : examples) {
        if (example.input.empty() || example.target.empty()) {
            throw std::invalid_argument("training example input and target must not be empty");
        }
    }
}

// {
//   責務: [escape_json: JSON の文字列の中に入れられるよう引用符・制御文字をエスケープする],
//   引数: [value: 元の文字列],
//   戻り値: [エスケープ後の文字列（両端の引用符は含まない）]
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
//   責務: [serialize_training_config: 学習設定を固定の順序・書式のJSON文字列にする],
//   処理: [1: validate_config で設定を検査する] [2: seed・epochs・checkpoint_interval_epochs を順に書く],
//   引数: [config: 学習の設定],
//   戻り値: [JSON文字列],
//   エラー: [std::invalid_argument: 設定の不正]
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
//   責務: [ReferenceTrainer::id: 参照実装の識別子を返す],
//   戻り値: [kadoka.reference_memorizer.v1]
// }
std::string ReferenceTrainer::id() const {
    return "kadoka.reference_memorizer.v1";
}

// {
//   責務: [ReferenceTrainer::train: 訓練データの件数を入力ごとに数え、epochごとに進捗とチェックポイントをhookへ渡す],
//   処理: [1: 設定・訓練・検証データを検査する] [2: counts_ をクリアする] [3: epochごとに件数を積み上げ指標を計算する]
//         [4: 進捗を渡し、間隔の倍数または最終epochでチェックポイントを渡す],
//   引数: [training: 訓練データ] [validation: 検証データ] [config: 学習の設定] [callbacks: 任意のhook],
//   戻り値: [epochごとの進捗の履歴],
//   副作用: [counts_ を更新する]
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
//   責務: [ReferenceTrainer::evaluate: 覚えた正解と一致する件数から正解率を計算する],
//   処理: [1: 入力ごとに最多の正解を選ぶ（同数は辞書順で小さい方）] [2: 正解と一致した件数を数える] [3: 件数0なら正解率は0とする],
//   引数: [examples: 評価するデータ],
//   戻り値: [件数・正解数・正解率],
//   エラー: [std::invalid_argument: 空の入力・正解]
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
//   責務: [ReferenceTrainer::serialize_checkpoint: 覚えた件数をJSON文字列にする],
//   処理: [1: 入力を辞書順に並べる] [2: 入力ごとに正解と件数を書く],
//   戻り値: [JSON文字列（schema・version・model を含む）]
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
