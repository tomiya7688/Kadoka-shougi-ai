#include "kadoka/training_sample/dataset_pool.hpp"

#include <stdexcept>
#include <string>
#include <system_error>

namespace kadoka::training_sample {
namespace {

/*
{
  "責務": "registry_directory: Dataset Pool 内のRegistry置き場を返す",
  "引数": "pool_directory: Dataset Pool の置き場",
  "戻り値": "registry 用ディレクトリ"
}
*/
std::filesystem::path registry_directory(const std::filesystem::path& pool_directory) {
    return pool_directory / "registry";
}

/*
{
  "責務": "sample_file: Dataset ID に対応する sample ファイルの場所を返す",
  "処理": "1: samples/<id>.jsonl を作る",
  "引数": "pool_directory: Dataset Pool の置き場, dataset_id: 検証済みのID",
  "戻り値": "sample ファイルのパス"
}
*/
std::filesystem::path sample_file(const std::filesystem::path& pool_directory, const std::string& dataset_id) {
    return pool_directory / "samples" / (dataset_id + ".jsonl");
}

} // namespace

/*
{
  "責務": "save_samples_to_dataset_pool: 経路付き学習sampleを Dataset Pool へ保存し、出自をRegistryへ登録する",
  "処理": "1: sampleと出自を検証する 2: 同じIDが未登録か確かめる 3: samples/<id>.jsonl へ書き出して読み直し一致を確かめる 4: Registry へ登録する 5: 失敗時は書き出したファイルを消す",
  "引数": "pool_directory: Dataset Pool の置き場, metadata: 登録する出自, samples: 保存するsample",
  "戻り値": "保存先と登録した内容",
  "エラー": "不正入力・登録済みID・既存ファイルの衝突・読み直し不一致は std::invalid_argument"
}
*/
DatasetPoolEntry save_samples_to_dataset_pool(const std::filesystem::path& pool_directory,
                                              const dataset::DatasetMetadata& metadata,
                                              const std::vector<TrainingSample>& samples) {
    if (samples.empty()) {
        throw std::invalid_argument("dataset pool needs at least one sample");
    }
    for (const TrainingSample& sample : samples) {
        validate(sample);
    }
    dataset::validate_metadata(metadata);

    std::filesystem::create_directories(registry_directory(pool_directory));
    std::filesystem::create_directories(pool_directory / "samples");
    dataset::DatasetRegistry registry(registry_directory(pool_directory));
    if (registry.get(metadata.dataset_id).has_value()) {
        throw std::invalid_argument("dataset_id is already registered: " + metadata.dataset_id);
    }

    const std::filesystem::path path = sample_file(pool_directory, metadata.dataset_id);
    if (std::filesystem::exists(path)) {
        throw std::invalid_argument("sample file already exists and would be overwritten: " + path.string());
    }

    try {
        export_json_lines(path, samples);
        const std::vector<TrainingSample> reloaded = load_json_lines(path);
        if (reloaded.size() != samples.size()) {
            throw std::invalid_argument("reloaded sample count differs from the saved samples");
        }
        for (std::size_t index = 0; index < samples.size(); ++index) {
            if (to_json_line(reloaded[index]) != to_json_line(samples[index])) {
                throw std::invalid_argument("reloaded sample differs from the saved sample");
            }
        }
        if (!registry.add(metadata)) {
            throw std::invalid_argument("dataset registry rejected the dataset: " + metadata.dataset_id);
        }
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        throw;
    }
    return DatasetPoolEntry{path, metadata, samples.size()};
}

/*
{
  "責務": "load_samples_from_dataset_pool: 登録済みDatasetのsampleを Dataset Pool から読み直す",
  "処理": "1: Registryに登録されているか確かめる 2: samples/<id>.jsonl を読んで返す",
  "引数": "pool_directory: Dataset Pool の置き場, dataset_id: 読み直すDataset",
  "戻り値": "保存時と同じ順のsample",
  "エラー": "未登録ID・欠けたファイル・不正なsampleは std::invalid_argument"
}
*/
std::vector<TrainingSample> load_samples_from_dataset_pool(const std::filesystem::path& pool_directory,
                                                           const std::string& dataset_id) {
    dataset::DatasetRegistry registry(registry_directory(pool_directory));
    if (!registry.get(dataset_id).has_value()) {
        throw std::invalid_argument("dataset_id is not registered: " + dataset_id);
    }
    const std::filesystem::path path = sample_file(pool_directory, dataset_id);
    if (!std::filesystem::exists(path)) {
        throw std::invalid_argument("sample file is missing: " + path.string());
    }
    return load_json_lines(path);
}

} // namespace kadoka::training_sample
