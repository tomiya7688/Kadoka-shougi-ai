#include "kadoka/training_sample/dataset_pool.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace kadoka::training_sample::dataset_pool {

namespace fs = std::filesystem;

namespace {

/*
{
  "責務": { "check_id": "Dataset ID を保存名として安全な形に限る（英数字・-・_、1〜128文字）" },
  "引数": { "dataset_id": "検査する ID" },
  "エラー": { "std::invalid_argument": "形式に合わない場合" }
}
*/
void check_id(const std::string& dataset_id) {
    const bool ok =
        !dataset_id.empty() && dataset_id.size() <= 128 &&
        std::all_of(dataset_id.begin(), dataset_id.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
        });
    if (!ok) {
        throw std::invalid_argument("dataset pool: invalid dataset id");
    }
}

/*
{
  "責務": { "read_file": "ファイル全体をバイト列として読む" },
  "引数": { "path": "読むファイル" },
  "戻り値": { "content": "ファイルの中身" },
  "エラー": { "std::runtime_error": "開けない場合" }
}
*/
std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("dataset pool: cannot open " + path.string());
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "write_atomic": "内容を一時ファイルへ書き、同じ場所への rename で公開する" },
  "引数": { "path": "公開先", "content": "書く内容" },
  "エラー": { "std::runtime_error": "書き込みか rename に失敗した場合" }
}
*/
void write_atomic(const fs::path& path, const std::string& content) {
    fs::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("dataset pool: cannot write " + temporary.string());
        }
        out << content;
        out.flush();
        if (!out) {
            throw std::runtime_error("dataset pool: write failed " + temporary.string());
        }
    }
    std::error_code error;
    fs::rename(temporary, path, error);
    if (error) {
        fs::remove(temporary);
        throw std::runtime_error("dataset pool: rename failed " + path.string());
    }
}

/*
{
  "責務": { "Manifest": "sample 本体の SHA-256 と件数を保持する（保存時の記録）" },
  "フィールド": {
    "sha256": "JSON Lines 本体のハッシュ",
    "count": "sample の件数"
  }
}
*/
struct Manifest {
    std::string sha256{};
    std::size_t count{0};
};

/*
{
  "責務": { "samples_dir": "Pool 内で sample と manifest を置くディレクトリを返す" },
  "引数": { "root": "Pool のルート" },
  "戻り値": { "path": "samples ディレクトリ" }
}
*/
fs::path samples_dir(const fs::path& root) {
    return root / "samples";
}

/*
{
  "責務": { "registry_dir": "Pool 内の Dataset Registry（メタデータ）のディレクトリを返す" },
  "引数": { "root": "Pool のルート" },
  "戻り値": { "path": "registry ディレクトリ" }
}
*/
fs::path registry_dir(const fs::path& root) {
    return root / "registry";
}

/*
{
  "責務": { "sample_path": "ID の sample JSON Lines のパスを返す" },
  "引数": { "root": "Pool のルート", "dataset_id": "Dataset ID" },
  "戻り値": { "path": "sample のパス" }
}
*/
fs::path sample_path(const fs::path& root, const std::string& dataset_id) {
    return samples_dir(root) / (dataset_id + ".jsonl");
}

/*
{
  "責務": { "manifest_path": "ID の manifest のパスを返す" },
  "引数": { "root": "Pool のルート", "dataset_id": "Dataset ID" },
  "戻り値": { "path": "manifest のパス" }
}
*/
fs::path manifest_path(const fs::path& root, const std::string& dataset_id) {
    return samples_dir(root) / (dataset_id + ".manifest");
}

/*
{
  "責務": { "parse_manifest": "manifest の文字列を読む（行形式: sha256 <hex> / count <n>）" },
  "引数": { "text": "manifest の中身" },
  "戻り値": { "manifest": "読んだ内容" },
  "エラー": { "std::runtime_error": "形式が合わない場合" }
}
*/
Manifest parse_manifest(const std::string& text) {
    Manifest manifest;
    std::istringstream lines(text);
    std::string key;
    bool has_sha = false;
    bool has_count = false;
    while (lines >> key) {
        if (key == "sha256") {
            lines >> manifest.sha256;
            has_sha = true;
        } else if (key == "count") {
            lines >> manifest.count;
            has_count = true;
        } else {
            throw std::runtime_error("dataset pool: invalid manifest");
        }
    }
    if (!has_sha || !has_count || manifest.sha256.size() != 64) {
        throw std::runtime_error("dataset pool: invalid manifest");
    }
    return manifest;
}

/*
{
  "責務": { "same_metadata": "既存の Dataset と新しい Dataset のメタデータが全項目で一致するかを比べる" },
  "引数": { "lhs": "比較元", "rhs": "比較先" },
  "戻り値": { "same": "全項目が一致すれば真" }
}
*/
bool same_metadata(const kadoka::dataset::DatasetMetadata& lhs, const kadoka::dataset::DatasetMetadata& rhs) {
    return lhs.dataset_id == rhs.dataset_id && lhs.source_type == rhs.source_type &&
           lhs.generator_model_id == rhs.generator_model_id &&
           lhs.generator_model_version == rhs.generator_model_version &&
           lhs.opponent_model_id == rhs.opponent_model_id && lhs.opponent_model_version == rhs.opponent_model_version &&
           lhs.parent_dataset_id == rhs.parent_dataset_id && lhs.generation == rhs.generation &&
           lhs.search_config_hash == rhs.search_config_hash && lhs.training_config_hash == rhs.training_config_hash &&
           lhs.created_at == rhs.created_at && lhs.license == rhs.license && lhs.role == rhs.role;
}

} // namespace

// 実装メモ: 既存の判定は、Registry の記録とハッシュの両方で行う（どちらか一方では中途半端な保存を見逃すため）。
PoolEntry save(const fs::path& root, const kadoka::dataset::DatasetMetadata& metadata,
               const std::vector<TrainingSample>& samples) {
    check_id(metadata.dataset_id);
    std::ostringstream serialized;
    write_json_lines(serialized, samples);
    const std::string content = serialized.str();
    const std::string hash = kadoka::dataset::sha256_hex(content);

    fs::create_directories(samples_dir(root));
    kadoka::dataset::DatasetRegistry registry(registry_dir(root));
    const auto existing = registry.get(metadata.dataset_id);
    if (existing.has_value()) {
        const std::string manifest_text = read_file(manifest_path(root, metadata.dataset_id));
        const Manifest manifest = parse_manifest(manifest_text);
        if (manifest.sha256 != hash || manifest.count != samples.size() || !same_metadata(*existing, metadata)) {
            throw std::runtime_error("dataset pool: dataset id already exists with different content");
        }
        return PoolEntry{*existing, hash, samples.size()};
    }

    if (!registry.add(metadata)) {
        throw std::runtime_error("dataset pool: registry rejected dataset");
    }
    try {
        write_atomic(sample_path(root, metadata.dataset_id), content);
        std::ostringstream manifest_text;
        manifest_text << "sha256 " << hash << "\ncount " << samples.size() << "\n";
        write_atomic(manifest_path(root, metadata.dataset_id), manifest_text.str());
    } catch (...) {
        static_cast<void>(registry.remove(metadata.dataset_id));
        throw;
    }
    return PoolEntry{metadata, hash, samples.size()};
}

// 実装メモ: 読み込み前に本体のハッシュを確かめ、改変された sample を読ませない。
LoadedDataset load(const fs::path& root, const std::string& dataset_id) {
    check_id(dataset_id);
    kadoka::dataset::DatasetRegistry registry(registry_dir(root));
    const auto metadata = registry.get(dataset_id);
    if (!metadata.has_value()) {
        throw std::runtime_error("dataset pool: dataset not found: " + dataset_id);
    }
    const Manifest manifest = parse_manifest(read_file(manifest_path(root, dataset_id)));
    const std::string content = read_file(sample_path(root, dataset_id));
    if (kadoka::dataset::sha256_hex(content) != manifest.sha256) {
        throw std::runtime_error("dataset pool: sample content does not match manifest: " + dataset_id);
    }
    LoadedDataset loaded;
    loaded.samples = load_json_lines(sample_path(root, dataset_id));
    if (loaded.samples.size() != manifest.count) {
        throw std::runtime_error("dataset pool: sample count does not match manifest: " + dataset_id);
    }
    loaded.entry = PoolEntry{*metadata, manifest.sha256, manifest.count};
    return loaded;
}

// 実装メモ: 共有は送り元で検証済みの内容だけを送り先へ書く。送り元の manifest は送り先へ持ち込まない。
PoolEntry share(const fs::path& source_root, const fs::path& destination_root, const std::string& dataset_id) {
    const LoadedDataset loaded = load(source_root, dataset_id);
    return save(destination_root, loaded.entry.metadata, loaded.samples);
}

} // namespace kadoka::training_sample::dataset_pool
