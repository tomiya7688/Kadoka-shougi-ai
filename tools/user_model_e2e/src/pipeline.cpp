#include "kadoka/user_model_e2e/pipeline.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/training/checkpoint_store.hpp"

#include <cmath>
#include <cstdint>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::user_model_e2e {

namespace {

// {
//   責務: [kTrainingEpochs: 煙試験に使う学習epoch数],
//   フィールド: [なし]
// }
constexpr int kTrainingEpochs = 40;

// {
//   責務: [kLearningRate: 学習率],
//   フィールド: [なし]
// }
constexpr double kLearningRate = 0.05;

// {
//   責務: [kSeed: 学習の乱数シード（同じ入力から同じ結果を得るため固定する）],
//   フィールド: [なし]
// }
constexpr std::uint64_t kSeed = 7;

// {
//   責務: [kConfigHash: 学習設定の識別子（checkpointの互換判定に使う）],
//   フィールド: [なし]
// }
constexpr const char* kConfigHash = "user-model-e2e-v1";

// {
//   責務: [kDatasetVersion: 学習データの版（checkpointの互換判定に使う）],
//   フィールド: [なし]
// }
constexpr const char* kDatasetVersion = "move-targets-v1";

// {
//   責務: [kCheckpointFileName: 保存するcheckpointのファイル名],
//   フィールド: [なし]
// }
constexpr const char* kCheckpointFileName = "user_model.ckpt";

// {
//   責務: [kCheckpointFormat: 登録するartifact形式の名前と版],
//   フィールド: [なし]
// }
constexpr const char* kCheckpointFormat = "kadoka.checkpoint.v1";

// {
//   責務: [training_config: 学習設定を作る],
//   処理: [1: 特徴量数・学習率・シード・識別子を入れる],
//   戻り値: [config: 学習設定]
// }
training::ReferenceTrainerConfig training_config() {
    training::ReferenceTrainerConfig config;
    config.feature_count = kMoveFeatureCount;
    config.learning_rate = kLearningRate;
    config.seed = kSeed;
    config.config_hash = kConfigHash;
    config.dataset_version = kDatasetVersion;
    return config;
}

// {
//   責務: [read_file_bytes: ファイルの中身をバイト列で読む],
//   引数: [path: ファイルの場所],
//   戻り値: [bytes: 中身],
//   エラー: [std::runtime_error: 開けない場合]
// }
std::string read_file_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open file: " + path.string());
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

} // namespace

// {
//   責務: [parse_number: 1つのセルを全文字消費で浮動小数へ変換する],
//   処理: [1: stod で変換する] [2: 文字が余れば拒否する],
//   引数: [cell: 数値を表すセル],
//   戻り値: [value: 変換した値],
//   副作用: [なし],
//   エラー: [数値でない・末尾に余分な文字がある場合は runtime_error]
// }
double parse_number(const std::string& cell) {
    std::size_t consumed = 0;
    double value = 0.0;
    try {
        value = std::stod(cell, &consumed);
    } catch (const std::exception&) {
        throw std::runtime_error("move dataset cell is not a number: " + cell);
    }
    if (consumed != cell.size()) {
        throw std::runtime_error("move dataset cell has trailing characters: " + cell);
    }
    return value;
}

// {
//   責務: [load_move_dataset: 指し手特徴量と目標値のCSVを学習データにする],
//   処理: [1: ヘッダを読み飛ばす] [2: 各行を特徴量6個と目標値1個に分ける] [3: 空のデータは拒否する],
//   引数: [path: CSVの場所],
//   戻り値: [data: 学習データ],
//   エラー: [std::runtime_error: 形式が不正、または行が無い場合]
// }
std::vector<training::TrainingExample> load_move_dataset(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot open move dataset: " + path.string());
    }
    std::vector<training::TrainingExample> data;
    std::string line;
    // 1. ヘッダ行を読み飛ばす。
    std::getline(input, line);
    // 2. 各行を特徴量と目標値に分ける。
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        std::istringstream fields(line);
        training::TrainingExample example;
        std::string cell;
        for (std::size_t index = 0; index < kMoveFeatureCount; ++index) {
            if (!std::getline(fields, cell, ',')) {
                throw std::runtime_error("move dataset row has too few feature columns");
            }
            example.features.push_back(parse_number(cell));
        }
        if (!std::getline(fields, cell, ',')) {
            throw std::runtime_error("move dataset row has no target column");
        }
        example.target = parse_number(cell);
        // 列が多い行は、列がずれたまま学習されないように拒否する。
        if (std::getline(fields, cell, ',')) {
            throw std::runtime_error("move dataset row has too many columns");
        }
        data.push_back(std::move(example));
    }
    // 3. 空のデータは学習できないので拒否する。
    if (data.empty()) {
        throw std::runtime_error("move dataset has no rows");
    }
    return data;
}

// {
//   責務: [train_and_register: 指し手データで線形モデルを学習し、checkpointを保存してレジストリへ登録する],
//   処理: [1: データを読んで学習する] [2: checkpointを保存しSHA-256を求める] [3: manifestを作ってレジストリへ登録する],
//   引数: [dataset: 学習データのCSV] [work_dir: checkpointの出力先] [registry: 登録先],
//   戻り値: [record: 登録内容と学習の要約]
// }
TrainedModelRecord train_and_register(const std::filesystem::path& dataset_csv, const std::filesystem::path& work_dir,
                                      model_registry::LocalModelRegistry& registry) {
    // 1. データを読んで学習する。損失が下がることを記録に残す。
    const std::vector<training::TrainingExample> data = load_move_dataset(dataset_csv);
    const training::ReferenceTrainerConfig config = training_config();
    training::LinearSgdTrainer trainer(config);
    const double first_loss = trainer.train_epoch(data);
    double last_loss = first_loss;
    for (int epoch = 1; epoch < kTrainingEpochs; ++epoch) {
        last_loss = trainer.train_epoch(data);
    }
    if (!std::isfinite(last_loss) || !(last_loss < first_loss)) {
        throw std::runtime_error("training loss did not decrease to a finite value");
    }

    // 2. checkpointを保存し、内容のSHA-256を求める。
    std::filesystem::create_directories(work_dir);
    const std::filesystem::path checkpoint = work_dir / kCheckpointFileName;
    std::filesystem::remove(checkpoint);
    training::save_checkpoint(checkpoint, trainer.save_state({{"loss", last_loss}}));

    // 3. manifestを作って登録する。
    model_registry::ModelManifest manifest;
    manifest.model_id = "kadoka.shogi.user-e2e";
    manifest.model_version = "1.0.0";
    manifest.model_type = "linear_move_scorer";
    manifest.artifact_format = kCheckpointFormat;
    manifest.artifact_format_version = 1;
    manifest.api_version = 1;
    manifest.artifact_sha256 = dataset::sha256_hex(read_file_bytes(checkpoint));
    manifest.source_kind = "user_trained";
    manifest.source_reference = "tests/fixtures/user_model_e2e/move_targets.csv";
    manifest.license = "CC0-1.0";
    manifest.runtime_id = "kadoka.linear_move_scorer.cpu";
    manifest.min_memory_mb = 1;
    manifest.min_threads = 1;
    registry.add(manifest);

    TrainedModelRecord record;
    record.manifest = manifest;
    record.checkpoint = checkpoint;
    record.first_loss = first_loss;
    record.last_loss = last_loss;
    return record;
}

// {
//   責務: [load_registered_engine: 登録済みモデルを互換判定と整合性確認を通して、指し手を選べるEngineにする],
//   処理: [1: manifestを取り出す] [2: 実行環境と互換か判定する] [3: checkpointのSHA-256を照合する] [4: checkpointを復元して重みを取り出す],
//   引数: [registry: 登録先] [model_id: モデルID] [model_version: 版] [checkpoint: checkpointの場所],
//   戻り値: [engine: 読み込んだEngine],
//   エラー: [std::runtime_error: 登録が無い・非互換・SHA-256不一致の場合]
// }
std::unique_ptr<Engine> load_registered_engine(const model_registry::LocalModelRegistry& registry,
                                               const std::string& model_id, const std::string& model_version,
                                               const std::filesystem::path& checkpoint) {
    // 1. 登録済みのmanifestを取り出す。
    const std::optional<model_registry::ModelManifest> manifest = registry.get(model_id, model_version);
    if (!manifest) {
        throw std::runtime_error("model is not registered: " + model_id + " " + model_version);
    }

    // 2. この実行環境と互換か判定する。
    model_registry::CompatibilityTarget target;
    target.api_version = 1;
    target.formats = {{kCheckpointFormat, 1}};
    target.runtime_id = "kadoka.linear_move_scorer.cpu";
    target.memory_mb = 512;
    target.threads = 1;
    const model_registry::CompatibilityResult compatibility = model_registry::check_compatibility(*manifest, target);
    if (!compatibility.compatible) {
        throw std::runtime_error("model is not compatible: " + compatibility.reason);
    }

    // 3. checkpointの内容が登録時のSHA-256と一致するか確かめる。
    if (dataset::sha256_hex(read_file_bytes(checkpoint)) != manifest->artifact_sha256) {
        throw std::runtime_error("checkpoint SHA-256 does not match the registered manifest");
    }

    // 4. checkpointを復元し、重みとバイアスを取り出して線形モデルにする。
    const training::ReferenceTrainerConfig config = training_config();
    const training::CheckpointState state = training::load_checkpoint(
        checkpoint, training::CheckpointCompatibility{config.config_hash, config.dataset_version});
    training::LinearSgdTrainer trainer(config);
    trainer.restore_state(state);
    return std::make_unique<LinearModelEngine>(trainer.weights(), trainer.bias(), model_id + "@" + model_version);
}

} // namespace kadoka::user_model_e2e
