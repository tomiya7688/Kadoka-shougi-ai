#include "kadoka/dataset/dataset_registry.hpp"

#include "kadoka/dataset/dataset_manifest.hpp"
#include "registry_storage.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::dataset {
namespace {

using detail::append_field;
using detail::read_field;
using detail::valid_id;
using detail::valid_text;

constexpr std::string_view kMagic = "kadoka.dataset_registry.v1\n";
constexpr std::uintmax_t kMaxRecordBytes = 1024ULL * 1024ULL;

// {
//   責務: [valid_hash: 空欄または小文字64桁SHA-256を認める],
//   引数: [hash: 設定hash],
//   戻り値: [valid: 形式が正しい場合true]
// }
bool valid_hash(std::string_view hash) {
    return hash.empty() || (hash.size() == 64 && std::all_of(hash.begin(), hash.end(), [](char digit) {
                                return (digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f');
                            }));
}

// {
//   責務: [valid_timestamp: 固定長UTC日時の数値と範囲を確認する],
//   引数: [value: YYYY-MM-DDTHH:MM:SSZ],
//   戻り値: [valid: 範囲内の場合true]
// }
bool valid_timestamp(std::string_view value) {
    if (value.size() != 20 || value[4] != '-' || value[7] != '-' || value[10] != 'T' || value[13] != ':' ||
        value[16] != ':' || value[19] != 'Z') {
        return false;
    }
    const std::array<std::size_t, 14> digits{0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17, 18};
    if (!std::all_of(digits.begin(), digits.end(),
                     [value](std::size_t pos) { return value[pos] >= '0' && value[pos] <= '9'; })) {
        return false;
    }
    const auto number = [value](std::size_t pos) { return 10 * (value[pos] - '0') + (value[pos + 1] - '0'); };
    const int month = number(5);
    const int day = number(8);
    const int year = 1000 * (value[0] - '0') + 100 * (value[1] - '0') + number(2);
    if (year == 0 || month < 1 || month > 12 || day < 1 || number(11) > 23 || number(14) > 59 || number(17) > 59) {
        return false;
    }
    const std::array<int, 12> days{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= days[static_cast<std::size_t>(month - 1)] + (month == 2 && leap ? 1 : 0);
}

// {
//   責務: [role_name: 用途を永続形式の固定文字列へ変換する],
//   引数: [role: 用途],
//   戻り値: [name: v1の用途名]
// }
std::string_view role_name(DatasetRole role) {
    switch (role) {
    case DatasetRole::training:
        return "training";
    case DatasetRole::validation:
        return "validation";
    case DatasetRole::benchmark:
        return "benchmark";
    case DatasetRole::league_eval:
        return "league_eval";
    }
    throw std::invalid_argument("invalid dataset role");
}

// {
//   責務: [parse_role: 保存済み用途名を厳格に復元する],
//   引数: [name: 用途名],
//   戻り値: [role: 対応する用途]
// }
DatasetRole parse_role(std::string_view name) {
    if (name == "training")
        return DatasetRole::training;
    if (name == "validation")
        return DatasetRole::validation;
    if (name == "benchmark")
        return DatasetRole::benchmark;
    if (name == "league_eval")
        return DatasetRole::league_eval;
    throw std::invalid_argument("invalid dataset role");
}

// {
//   責務: [encode: 13項目を固定順のv1 recordへ変換する],
//   引数: [metadata: 保存対象],
//   戻り値: [record: バージョン付きrecord]
// }
std::string encode(const DatasetMetadata& metadata) {
    std::string record(kMagic);
    append_field(record, metadata.dataset_id);
    append_field(record, metadata.source_type);
    append_field(record, metadata.generator_model_id);
    append_field(record, metadata.generator_model_version);
    append_field(record, metadata.opponent_model_id);
    append_field(record, metadata.opponent_model_version);
    append_field(record, metadata.parent_dataset_id);
    append_field(record, std::to_string(metadata.generation));
    append_field(record, metadata.search_config_hash);
    append_field(record, metadata.training_config_hash);
    append_field(record, metadata.created_at);
    append_field(record, metadata.license);
    append_field(record, role_name(metadata.role));
    return record;
}

// {
//   責務: [decode: v1 recordの全項目と終端を検証して復元する],
//   引数: [record: 保存内容],
//   戻り値: [metadata: 復元したDataset]
// }
DatasetMetadata decode(std::string_view record) {
    if (!record.starts_with(kMagic)) {
        throw std::invalid_argument("unsupported dataset record version");
    }
    std::size_t offset = kMagic.size();
    DatasetMetadata metadata;
    metadata.dataset_id = read_field(record, offset);
    metadata.source_type = read_field(record, offset);
    metadata.generator_model_id = read_field(record, offset);
    metadata.generator_model_version = read_field(record, offset);
    metadata.opponent_model_id = read_field(record, offset);
    metadata.opponent_model_version = read_field(record, offset);
    metadata.parent_dataset_id = read_field(record, offset);
    const auto generation = read_field(record, offset);
    const auto [end, error] =
        std::from_chars(generation.data(), generation.data() + generation.size(), metadata.generation);
    if (error != std::errc{} || end != generation.data() + generation.size() || generation.empty()) {
        throw std::invalid_argument("invalid dataset generation");
    }
    metadata.search_config_hash = read_field(record, offset);
    metadata.training_config_hash = read_field(record, offset);
    metadata.created_at = read_field(record, offset);
    metadata.license = read_field(record, offset);
    metadata.role = parse_role(read_field(record, offset));
    if (offset != record.size()) {
        throw std::invalid_argument("trailing dataset record data");
    }
    validate_metadata(metadata);
    return metadata;
}

// {
//   責務: [record_path: 検証済みIDをregistry内のファイル名にする],
//   引数: [directory: 保存先] [id: Dataset ID],
//   戻り値: [path: 対応record]
// }
std::filesystem::path record_path(const std::filesystem::path& directory, const std::string& id) {
    if (!valid_id(id)) {
        throw std::invalid_argument("invalid dataset id");
    }
    return directory / (id + ".dataset");
}

} // namespace

// {
//   責務: [validate_metadata: Datasetの出自と保存可能な値域を検証する],
//   引数: [metadata: 検証対象],
//   戻り値: []
// }
void validate_metadata(const DatasetMetadata& metadata) {
    if (!valid_id(metadata.dataset_id) ||
        (metadata.source_type != "self_play" && metadata.source_type != "imported" &&
         metadata.source_type != "derived" && metadata.source_type != "external") ||
        !valid_text(metadata.generator_model_id, false) || !valid_text(metadata.generator_model_version, false) ||
        !valid_text(metadata.opponent_model_id, false) || !valid_text(metadata.opponent_model_version, false) ||
        metadata.generator_model_id.empty() != metadata.generator_model_version.empty() ||
        metadata.opponent_model_id.empty() != metadata.opponent_model_version.empty() ||
        (!metadata.parent_dataset_id.empty() && !valid_id(metadata.parent_dataset_id)) ||
        metadata.parent_dataset_id == metadata.dataset_id ||
        (metadata.source_type == "derived") != !metadata.parent_dataset_id.empty() ||
        !valid_hash(metadata.search_config_hash) || !valid_hash(metadata.training_config_hash) ||
        !valid_timestamp(metadata.created_at) || !valid_text(metadata.license, true)) {
        throw std::invalid_argument("invalid dataset metadata");
    }
    static_cast<void>(role_name(metadata.role));
    if (metadata.parent_dataset_id.empty() && metadata.generation != 0) {
        throw std::invalid_argument("root dataset generation must be zero");
    }
}

// {
//   責務: [DatasetRegistry: 保存先を作り以降の操作を限定する],
//   引数: [directory: registry専用保存先],
//   戻り値: [registry: 利用可能な保存先]
// }
DatasetRegistry::DatasetRegistry(std::filesystem::path directory) : directory_(std::move(directory)) {
    if (directory_.empty()) {
        throw std::invalid_argument("empty dataset registry directory");
    }
    std::filesystem::create_directories(directory_);
}

// {
//   責務: [add: 排他の下で親と世代を照合し、同期した一時ファイルからrecordを公開する],
//   引数: [metadata: 登録対象],
//   戻り値: [added: 新規登録時true。v1 recordかv2 manifestが同じIDで存在すればfalse]
// }
bool DatasetRegistry::add(const DatasetMetadata& metadata) {
    validate_metadata(metadata);
    const auto destination = record_path(directory_, metadata.dataset_id);
    const detail::RegistryLock lock(directory_);
    detail::recover_temporaries(directory_);
    if (std::filesystem::exists(std::filesystem::symlink_status(destination))) {
        static_cast<void>(get(metadata.dataset_id));
        return false;
    }
    if (ManifestRegistry(directory_).get(metadata.dataset_id)) {
        return false;
    }
    if (!metadata.parent_dataset_id.empty()) {
        const auto parent = get(metadata.parent_dataset_id);
        if (!parent || parent->generation == std::numeric_limits<std::uint32_t>::max() ||
            metadata.generation != parent->generation + 1) {
            throw std::invalid_argument("missing parent or invalid dataset generation");
        }
    }
    detail::publish_file(destination, encode(metadata));
    return true;
}

// {
//   責務: [remove: 子の参照と内容manifestを保護して存在するrecordを削除する],
//   引数: [dataset_id: 対象ID],
//   戻り値: [removed: 削除した場合true],
//   エラー: [v1の子・v2の子・同じIDのv2 manifestがあればstd::invalid_argument]
// }
bool DatasetRegistry::remove(const std::string& dataset_id) {
    static_cast<void>(record_path(directory_, dataset_id));
    const detail::RegistryLock lock(directory_);
    if (!get(dataset_id)) {
        return false;
    }
    for (const auto& metadata : list()) {
        if (metadata.parent_dataset_id == dataset_id) {
            throw std::invalid_argument("dataset has children");
        }
    }
    for (const auto& manifest : ManifestRegistry(directory_).list()) {
        if (manifest.metadata.dataset_id == dataset_id ||
            std::find(manifest.parent_ids.begin(), manifest.parent_ids.end(), dataset_id) !=
                manifest.parent_ids.end()) {
            throw std::invalid_argument("dataset is referenced by a content manifest");
        }
    }
    const bool removed = std::filesystem::remove(record_path(directory_, dataset_id));
    detail::sync_directory(directory_);
    return removed;
}

// {
//   責務: [get: IDに対応するrecordのファイル名・祖先参照・世代を照合する],
//   引数: [dataset_id: 対象ID],
//   戻り値: [metadata: 存在する場合の内容]
// }
std::optional<DatasetMetadata> DatasetRegistry::get(const std::string& dataset_id) const {
    const auto path = record_path(directory_, dataset_id);
    if (!std::filesystem::exists(std::filesystem::symlink_status(path))) {
        return std::nullopt;
    }
    auto metadata = decode(detail::read_file(path, kMaxRecordBytes));
    if (metadata.dataset_id != dataset_id) {
        throw std::invalid_argument("dataset filename and content mismatch");
    }
    DatasetMetadata descendant = metadata;
    while (!descendant.parent_dataset_id.empty()) {
        const auto parent_path = record_path(directory_, descendant.parent_dataset_id);
        if (!std::filesystem::exists(std::filesystem::symlink_status(parent_path))) {
            throw std::invalid_argument("orphaned dataset record");
        }
        auto parent = decode(detail::read_file(parent_path, kMaxRecordBytes));
        if (parent.dataset_id != descendant.parent_dataset_id ||
            parent.generation == std::numeric_limits<std::uint32_t>::max() ||
            descendant.generation != parent.generation + 1) {
            throw std::invalid_argument("orphaned dataset record");
        }
        descendant = std::move(parent);
    }
    return metadata;
}

// {
//   責務: [list: v1 recordだけを読みID順に返す],
//   戻り値: [datasets: 登録済みDataset]
// }
std::vector<DatasetMetadata> DatasetRegistry::list() const {
    std::vector<DatasetMetadata> result;
    for (const auto& entry : std::filesystem::directory_iterator(directory_)) {
        if (entry.path().extension() == ".dataset") {
            const auto id = entry.path().stem().string();
            auto metadata = decode(detail::read_file(entry.path(), kMaxRecordBytes));
            if (metadata.dataset_id != id) {
                throw std::invalid_argument("dataset filename and content mismatch");
            }
            result.push_back(std::move(metadata));
        }
    }
    std::sort(result.begin(), result.end(),
              [](const auto& left, const auto& right) { return left.dataset_id < right.dataset_id; });
    for (const auto& metadata : result) {
        if (metadata.parent_dataset_id.empty()) {
            continue;
        }
        const auto parent =
            std::lower_bound(result.begin(), result.end(), metadata.parent_dataset_id,
                             [](const auto& candidate, const auto& id) { return candidate.dataset_id < id; });
        if (parent == result.end() || parent->dataset_id != metadata.parent_dataset_id ||
            parent->generation == std::numeric_limits<std::uint32_t>::max() ||
            metadata.generation != parent->generation + 1) {
            throw std::invalid_argument("orphaned dataset record");
        }
    }
    return result;
}

// {
//   責務: [list_by_role: 他用途を混ぜず指定用途だけ返す],
//   引数: [role: 用途],
//   戻り値: [datasets: 指定用途のDataset]
// }
std::vector<DatasetMetadata> DatasetRegistry::list_by_role(DatasetRole role) const {
    static_cast<void>(role_name(role));
    auto result = list();
    std::erase_if(result, [role](const auto& metadata) { return metadata.role != role; });
    return result;
}

} // namespace kadoka::dataset
