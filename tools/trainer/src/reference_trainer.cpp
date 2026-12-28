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
  "責務": { "validate_config": "学習設定の値が学習に使える範囲かを確かめる" },
  "処理": ["epochs が0でないか確かめる", "checkpoint_interval_epochs が0でないか確かめる"],
  "引数": { "config": "検証する学習設定" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "epochs または checkpoint_interval_epochs が0のとき" }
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
  "責務": { "validate_examples": "例の入力と正解がどちらも空でないかを確かめる" },
  "処理": ["各例の input と target が空でないか確かめる"],
  "引数": { "examples": "検証する例の並び" },
  "エラー": { "std::invalid_argument": "空の input または target を含むとき" }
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
  "責務": { "escape_json": "文字列を JSON の文字列リテラルの中で使える形にする" },
  "処理": ["引用符・バックスラッシュ・改行などを escape する", "0x20 未満の制御文字を \\u00XX 形式にする"],
  "引数": { "value": "変換する文字列" },
  "戻り値": { "escaped": "escape 後の文字列（前後の引用符は含まない）" }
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
  "責務": { "serialize_training_config": "学習設定を JSON 文字列にする" },
  "処理": ["設定を検証する", "schema・version・各設定値を順に書き出す"],
  "引数": { "config": "変換する学習設定" },
  "戻り値": { "json": "schema と version を含む JSON 文字列" },
  "エラー": { "std::invalid_argument": "設定値が不正なとき" }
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
  "責務": { "id": "参照学習器の識別子を返す" },
  "戻り値": { "id": "kadoka.reference_memorizer.v1" }
}
*/
std::string ReferenceTrainer::id() const {
    return "kadoka.reference_memorizer.v1";
}

/*
{
  "責務": { "train": "出現回数を世代ごとに積み上げ、各世代の評価を記録する" },
  "処理": [
    "設定と例を検証する",
    "学習データが空でないか確かめる",
    "出現回数の表を初期化する",
    "世代ごとに学習データを数え、学習と検証の評価を記録する",
    "hook へ進捗を渡し、間隔と最終世代でチェックポイントを渡す"
  ],
  "引数": {
    "training": "学習に使う例（空不可）",
    "validation": "検証に使う例",
    "config": "学習設定",
    "callbacks": "進捗とチェックポイントの hook"
  },
  "戻り値": { "result": "世代ごとの進捗履歴" },
  "副作用": { "counts_": "学習のたびに初期化して数え直す" },
  "エラー": { "std::invalid_argument": "設定値・例・学習データが不正なとき" }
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
  "責務": { "evaluate": "入力ごとの最頻の正解と、例の正解を比べて正解率を求める" },
  "処理": ["例を検証する", "入力ごとに最頻の正解を選ぶ", "一致数から正解率を求める"],
  "引数": { "examples": "評価する例" },
  "戻り値": { "metrics": "件数・正解数・正解率" },
  "エラー": { "std::invalid_argument": "入力か正解が空の例があるとき" }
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
  "責務": { "serialize_checkpoint": "出現回数の表を、チェックポイントの JSON 文字列にする" },
  "処理": ["入力と正解の順に JSON オブジェクトを組み立てる", "正解ごとの回数を書き出す"],
  "戻り値": { "json": "schema と version と model を含む JSON 文字列" }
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
