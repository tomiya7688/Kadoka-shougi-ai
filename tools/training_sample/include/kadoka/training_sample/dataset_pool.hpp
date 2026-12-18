#pragma once

#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace kadoka::training_sample {

/*
{
  "責務": "DatasetPoolEntry: 保存したDatasetの場所と内容を返す",
  "フィールド": "sample_path: sampleファイル, metadata: 登録した出自, sample_count: 保存したsample数"
}
*/
struct DatasetPoolEntry {
    std::filesystem::path sample_path;
    dataset::DatasetMetadata metadata;
    std::size_t sample_count{0};
};

/*
{
  "責務": "save_samples_to_dataset_pool: 経路付き学習sampleを Dataset Pool へ保存し、出自をRegistryへ登録する",
  "処理": "1: sampleと出自を検証する 2: 同じIDが未登録か確かめる 3: samples/<id>.jsonl へ書き出して読み直し一致を確かめる 4: DatasetRegistry へ登録する 5: 失敗時は書き出したファイルを消す",
  "引数": "pool_directory: Dataset Pool の置き場（registry/ と samples/ を作る）, metadata: 登録する出自, samples: 保存するsample（空不可）",
  "戻り値": "保存先のsampleファイルと登録したmetadata",
  "エラー": "不正入力・登録済みID・既存ファイルの衝突・読み直し不一致なら std::invalid_argument",
  "補足": "sampleのmoves_usiを含むため経路履歴は失われない"
}
*/
[[nodiscard]] DatasetPoolEntry save_samples_to_dataset_pool(const std::filesystem::path& pool_directory,
                                                            const dataset::DatasetMetadata& metadata,
                                                            const std::vector<TrainingSample>& samples);

/*
{
  "責務": "load_samples_from_dataset_pool: 登録済みDatasetのsampleを Dataset Pool から読み直す",
  "処理": "1: Registryに登録されているか確かめる 2: samples/<id>.jsonl を読み、sampleを検証して返す",
  "引数": "pool_directory: Dataset Pool の置き場, dataset_id: 読み直すDataset",
  "戻り値": "保存時と同じ順のsample",
  "エラー": "未登録ID・欠けたファイル・不正なsampleなら std::invalid_argument"
}
*/
[[nodiscard]] std::vector<TrainingSample> load_samples_from_dataset_pool(const std::filesystem::path& pool_directory,
                                                                         const std::string& dataset_id);

} // namespace kadoka::training_sample
