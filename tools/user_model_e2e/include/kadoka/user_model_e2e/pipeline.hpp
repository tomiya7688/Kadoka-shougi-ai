#pragma once

// {
//   責務: [ユーザーモデルの作成・登録・読み込みを1つの流れとして提供する],
//   依存: [kadoka_shogi_reference_trainer（学習）, kadoka_shogi_checkpoint_store（保存）, kadoka_shogi_model_registry（登録・互換判定）]
// }

#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/training/reference_trainer.hpp"
#include "kadoka/user_model_e2e/linear_model_engine.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::user_model_e2e {

// {
//   責務: [TrainedModelRecord: 作成したモデルの登録内容と学習の要約を保持する],
//   フィールド: [manifest: 登録したmanifest] [checkpoint: checkpointの場所] [first_loss: 最初のepochの損失] [last_loss: 最後のepochの損失]
// }
struct TrainedModelRecord {
    model_registry::ModelManifest manifest{};
    std::filesystem::path checkpoint{};
    double first_loss = 0.0;
    double last_loss = 0.0;
};

// {
//   責務: [load_move_dataset: 指し手特徴量と目標値のCSVを学習データにする],
//   処理: [1: ヘッダを読み飛ばす] [2: 各行を特徴量6個と目標値1個に分ける] [3: 空のデータは拒否する],
//   引数: [path: CSVの場所],
//   戻り値: [data: 学習データ],
//   エラー: [std::runtime_error: 形式が不正、または行が無い場合]
// }
[[nodiscard]] std::vector<training::TrainingExample> load_move_dataset(const std::filesystem::path& path);

// {
//   責務: [train_and_register: 指し手データで線形モデルを学習し、checkpointを保存してレジストリへ登録する],
//   処理: [1: データを読んで学習する] [2: checkpointを保存しSHA-256を求める] [3: manifestを作ってレジストリへ登録する],
//   引数: [dataset_csv: 学習データのCSV] [work_dir: checkpointの出力先] [registry: 登録先],
//   戻り値: [record: 登録内容と学習の要約]
// }
[[nodiscard]] TrainedModelRecord train_and_register(const std::filesystem::path& dataset_csv,
                                                    const std::filesystem::path& work_dir,
                                                    model_registry::LocalModelRegistry& registry);

// {
//   責務: [load_registered_engine: 登録済みモデルを互換判定と整合性確認を通して、指し手を選べるEngineにする],
//   処理: [1: manifestを取り出す] [2: 実行環境と互換か判定する] [3: checkpointのSHA-256を照合する] [4: checkpointを復元して重みを取り出す],
//   引数: [registry: 登録先] [model_id: モデルID] [model_version: 版] [checkpoint: checkpointの場所],
//   戻り値: [engine: 読み込んだEngine],
//   エラー: [std::runtime_error: 登録が無い・非互換・SHA-256不一致の場合]
// }
[[nodiscard]] std::unique_ptr<Engine> load_registered_engine(const model_registry::LocalModelRegistry& registry,
                                                             const std::string& model_id,
                                                             const std::string& model_version,
                                                             const std::filesystem::path& checkpoint);

} // namespace kadoka::user_model_e2e
