#include "kadoka/training/trainer.hpp"

#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace kadoka::shogi::training {
namespace {

/*
{
  "責務": { "validate_config": "学習設定の epochs と checkpoint 間隔が 0 でないことを確かめる" },
  "引数": { "config": "検査する学習設定" },
  "副作用": [],
  "エラー": { "std::invalid_argument": "epochs または checkpoint 間隔が 0 の場合" }
}
*/
void validate_config(const TrainingConfig& config) {
    if (config.epochs == 0) {
        throw std::invalid_argument("training epochs must be greater than zero");
    }
    if (config.checkpoint_interval_epochs == 0) {
        throw std::invalid_argument("checkpoint interval must be greater than zero");
    }
}

/*
{
  "責務": { "validate_examples": "全件の入力と正解が空でないことを確かめる" },
  "引数": { "examples": "検査する学習・評価データ" },
  "副作用": [],
  "エラー": { "std::invalid_argument": "入力または正解が空の件がある場合" }
}
*/
void validate_examples(std::span<const TrainingExample> examples) {
    for (const TrainingExample& example : examples) {
        if (example.input.empty() || example.target.empty()) {
            throw std::invalid_argument("training example input and target must not be empty");
        }
    }
}

/*
{
  "責務": { "escape_json": "JSON の文字列に入れるため、引用符・円記号・制御文字をエスケープする" },
  "引数": { "value": "元の文字列" },
  "戻り値": { "escaped": "エスケープ後の文字列" },
  "副作用": [],
  "エラー": {}
}
*/
std::string escape_json(std::string_view value) {
    std::string escaped;
    for (const unsigned char ch : value) {
        switch (ch) {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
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

/*
{
  "責務": { "serialize_training_config": "学習設定を安定した JSON 文字列にする" },
  "処理": ["設定を検査する", "schema・version・seed・epochs・checkpoint 間隔を並べる"],
  "引数": { "config": "学習設定" },
  "戻り値": { "json": "設定を表す文字列" },
  "副作用": [],
  "エラー": { "std::invalid_argument": "epochs または checkpoint 間隔が 0 の場合" }
}
*/
std::string serialize_training_config(const TrainingConfig& config) {
    validate_config(config);
    std::ostringstream out;
    out << "{\"schema\":\"kadoka.training_config\",\"version\":1,\"seed\":" << config.seed
        << ",\"epochs\":" << config.epochs << ",\"checkpoint_interval_epochs\":" << config.checkpoint_interval_epochs
        << '}';
    return out.str();
}

/*
{
  "責務": { "id": "参照実装の識別子を返す" },
  "戻り値": { "id": "kadoka.reference_memorizer.v1" },
  "副作用": [],
  "エラー": {}
}
*/
std::string ReferenceTrainer::id() const {
    return "kadoka.reference_memorizer.v1";
}

/*
{
  "責務": { "train": "入力と正解の件数を epoch ごとに数え直し、進捗とチェックポイントを hook へ渡す" },
  "処理": [
    "設定と入力を検査する",
    "件数の表を空にする",
    "epoch ごとに件数を加え、訓練と検証を評価する",
    "進捗を hook へ渡す",
    "間隔の倍数と最後の epoch でチェックポイントを hook へ渡す"
  ],
  "引数": {
    "training": "訓練データ（空不可）",
    "validation": "検証データ（空可）",
    "config": "学習設定",
    "callbacks": "任意の hook"
  },
  "戻り値": { "result": "epoch ごとの進捗の履歴" },
  "副作用": ["件数の表を作り直す", "hook を呼ぶ"],
  "エラー": { "std::invalid_argument": "設定・入力が不正な場合" }
}
*/
TrainingResult ReferenceTrainer::train(std::span<const TrainingExample> training,
                                       std::span<const TrainingExample> validation, const TrainingConfig& config,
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
        if (callbacks.on_progress)
            callbacks.on_progress(progress);

        if (callbacks.on_checkpoint && (epoch % config.checkpoint_interval_epochs == 0 || epoch == config.epochs)) {
            callbacks.on_checkpoint(TrainerCheckpoint{
                id(),
                epoch,
                serialize_checkpoint(),
            });
        }
    }
    return result;
}

/*
{
  "責務": { "evaluate": "覚えた正解と一致する件数から正解率を計算する" },
  "処理": [
    "入力を検査する",
    "入力ごとに覚えた正解を選ぶ（件数が最も多い正解。同数は辞書順で小さい方）",
    "覚えた正解と一致する件数を数え、正解率を計算する"
  ],
  "引数": { "examples": "評価データ" },
  "戻り値": { "metrics": "件数・正解数・正解率（件数0のときは正解率0）" },
  "副作用": [],
  "エラー": { "std::invalid_argument": "入力または正解が空の件がある場合" }
}
*/
EvaluationMetrics ReferenceTrainer::evaluate(std::span<const TrainingExample> examples) const {
    validate_examples(examples);
    EvaluationMetrics metrics;
    metrics.samples = examples.size();
    for (const TrainingExample& example : examples) {
        const auto input = counts_.find(example.input);
        if (input == counts_.end() || input->second.empty())
            continue;

        auto best = input->second.begin();
        for (auto candidate = std::next(best); candidate != input->second.end(); ++candidate) {
            if (candidate->second > best->second)
                best = candidate;
        }
        if (best->first == example.target)
            ++metrics.correct;
    }
    if (metrics.samples != 0) {
        metrics.accuracy = static_cast<double>(metrics.correct) / static_cast<double>(metrics.samples);
    }
    return metrics;
}

/*
{
  "責務": { "serialize_checkpoint": "覚えた件数を checkpoint の JSON 文字列にする" },
  "戻り値": { "json": "schema・version・入力ごとの正解件数を含む文字列" },
  "副作用": [],
  "エラー": {}
}
*/
std::string ReferenceTrainer::serialize_checkpoint() const {
    std::ostringstream out;
    out << "{\"schema\":\"kadoka.reference_trainer_checkpoint\",\"version\":1,\"model\":{";
    bool first_input = true;
    for (const auto& [input, targets] : counts_) {
        if (!first_input)
            out << ',';
        first_input = false;
        out << '"' << escape_json(input) << "\":{";
        bool first_target = true;
        for (const auto& [target, count] : targets) {
            if (!first_target)
                out << ',';
            first_target = false;
            out << '"' << escape_json(target) << "\":" << count;
        }
        out << '}';
    }
    out << "}}";
    return out.str();
}

} // namespace kadoka::shogi::training
