#include "kadoka/dataset/dataset_manifest.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
#include "registry_storage.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::dataset {
namespace {

using detail::append_field;
using detail::read_field;

constexpr std::string_view kMagic = "kadoka.dataset_manifest.v2\n";
// 形式上の上限。これを超える内容は複数のDatasetに分けて公開する
constexpr std::uintmax_t kMaxManifestBytes = 64ULL * 1024ULL * 1024ULL;
constexpr std::uintmax_t kMaxShardBytes = 1024ULL * 1024ULL * 1024ULL;
// record末尾の"64:<hash>"の長さ
constexpr std::size_t kTrailerBytes = 67;

// {
//   責務: [reject: 違反理由を付けて入力を拒否する],
//   引数: [reason: 理由],
//   戻り値: []
// }
[[noreturn]] void reject(const std::string& reason) {
    throw std::invalid_argument(reason);
}

// {
//   責務: [is_sha256: 小文字64桁の16進数か判定する],
//   引数: [hash: 候補],
//   戻り値: [valid: 形式が正しい場合true]
// }
bool is_sha256(std::string_view hash) {
    return hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

// {
//   責務: [is_source: 元の出所として使える値か判定する],
//   引数: [source: 候補],
//   戻り値: [valid: self_play・imported・externalならtrue]
// }
bool is_source(std::string_view source) {
    return source == "self_play" || source == "imported" || source == "external";
}

// {
//   責務: [valid_shard_name: directory外を指せないfile名だけを認める],
//   引数: [name: 候補],
//   戻り値: [valid: 使用できる場合true]
// }
bool valid_shard_name(std::string_view name) {
    return !name.empty() && name.size() <= 255 && name.front() != '.' &&
           name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._-") == std::string_view::npos;
}

// {
//   責務: [compute_content_sha256: file名・ID・並び順に依らない内容hashを作る],
//   引数: [manifest: 対象],
//   戻り値: [hash: shard hashと対局内容hashの整列列のSHA-256]
// }
std::string compute_content_sha256(const DatasetManifest& manifest) {
    std::vector<std::string> shards;
    std::vector<std::string> games;
    for (const auto& shard : manifest.shards) {
        shards.push_back(shard.sha256);
    }
    for (const auto& game : manifest.games) {
        games.push_back(game.content_sha256);
    }
    std::sort(shards.begin(), shards.end());
    std::sort(games.begin(), games.end());
    std::string joined = "shards\n";
    for (const auto& hash : shards) {
        joined += hash + '\n';
    }
    joined += "games\n";
    for (const auto& hash : games) {
        joined += hash + '\n';
    }
    return sha256_hex(joined);
}

// {
//   責務: [validate_manifest: 単体で判定できる形式と値域を検証する],
//   引数: [manifest: 対象],
//   戻り値: []
// }
void validate_manifest(const DatasetManifest& manifest) {
    if (!manifest.metadata.parent_dataset_id.empty()) {
        reject("manifest parents must be listed in parent_ids");
    }
    auto metadata = manifest.metadata;
    std::set<std::string> parents;
    for (const auto& parent : manifest.parent_ids) {
        if (!detail::valid_id(parent) || parent == metadata.dataset_id || !parents.insert(parent).second) {
            reject("invalid or duplicate parent id");
        }
    }
    // v1の検証を再利用するため、代表の親を1件だけ入れた複製を検査する
    if (!manifest.parent_ids.empty()) {
        metadata.parent_dataset_id = manifest.parent_ids.front();
    }
    validate_metadata(metadata);
    if (manifest.shards.empty() || manifest.games.empty()) {
        reject("manifest needs at least one shard and one game");
    }
    std::set<std::string> names;
    for (const auto& shard : manifest.shards) {
        if (!valid_shard_name(shard.name) || !is_sha256(shard.sha256) || shard.byte_size > kMaxShardBytes ||
            !names.insert(shard.name).second) {
            reject("invalid dataset shard");
        }
    }
    std::set<std::string> game_ids;
    for (const auto& game : manifest.games) {
        if (!detail::valid_text(game.game_id, true) || !detail::valid_text(game.series_id, true) ||
            !is_sha256(game.content_sha256) || !is_source(game.source) || !game_ids.insert(game.game_id).second) {
            reject("invalid dataset game");
        }
        if (manifest.metadata.source_type != "derived" && game.source != manifest.metadata.source_type) {
            reject("game source differs from dataset source_type");
        }
    }
}

// {
//   責務: [role_field: 用途をv1と同じ固定文字列へ変換する],
//   引数: [role: 用途],
//   戻り値: [name: 用途名]
// }
std::string_view role_field(DatasetRole role) {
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
    reject("invalid dataset role");
}

// {
//   責務: [encode: manifestを長さ付きfieldと末尾hashのrecordへ変換する],
//   引数: [manifest: 対象],
//   戻り値: [record: v2 record]
// }
std::string encode(const DatasetManifest& manifest) {
    const auto& metadata = manifest.metadata;
    std::string record(kMagic);
    for (const auto* value :
         {&metadata.dataset_id, &metadata.source_type, &metadata.generator_model_id, &metadata.generator_model_version,
          &metadata.opponent_model_id, &metadata.opponent_model_version, &metadata.search_config_hash,
          &metadata.training_config_hash, &metadata.created_at, &metadata.license, &manifest.content_sha256}) {
        append_field(record, *value);
    }
    append_field(record, std::to_string(metadata.generation));
    append_field(record, role_field(metadata.role));
    append_field(record, std::to_string(manifest.parent_ids.size()));
    for (const auto& parent : manifest.parent_ids) {
        append_field(record, parent);
    }
    append_field(record, std::to_string(manifest.shards.size()));
    for (const auto& shard : manifest.shards) {
        append_field(record, shard.name);
        append_field(record, shard.sha256);
        append_field(record, std::to_string(shard.byte_size));
    }
    append_field(record, std::to_string(manifest.games.size()));
    for (const auto& game : manifest.games) {
        append_field(record, game.game_id);
        append_field(record, game.series_id);
        append_field(record, game.content_sha256);
        append_field(record, game.source);
    }
    const auto digest = sha256_hex(record);
    append_field(record, digest);
    return record;
}

// {
//   責務: [read_number: 10進数のfieldを厳格に読む],
//   引数: [record: 保存内容] [offset: 読み取り位置],
//   戻り値: [value: 数値]
// }
std::uint64_t read_number(std::string_view record, std::size_t& offset) {
    const auto text = read_field(record, offset);
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) {
        reject("invalid manifest number");
    }
    return value;
}

// {
//   責務: [decode: 末尾hashと全項目を検証してmanifestを復元する],
//   引数: [record: 保存内容],
//   戻り値: [manifest: 復元した内容]
// }
DatasetManifest decode(std::string_view record) {
    if (!record.starts_with(kMagic) || record.size() < kMagic.size() + kTrailerBytes) {
        reject("unsupported or truncated dataset manifest");
    }
    const auto body = record.substr(0, record.size() - kTrailerBytes);
    std::size_t offset = body.size();
    if (read_field(record, offset) != sha256_hex(body) || offset != record.size()) {
        reject("dataset manifest hash mismatch");
    }
    offset = kMagic.size();
    DatasetManifest manifest;
    auto& metadata = manifest.metadata;
    for (auto* value :
         {&metadata.dataset_id, &metadata.source_type, &metadata.generator_model_id, &metadata.generator_model_version,
          &metadata.opponent_model_id, &metadata.opponent_model_version, &metadata.search_config_hash,
          &metadata.training_config_hash, &metadata.created_at, &metadata.license, &manifest.content_sha256}) {
        *value = read_field(body, offset);
    }
    const auto generation = read_number(body, offset);
    if (generation > std::numeric_limits<std::uint32_t>::max()) {
        reject("invalid manifest generation");
    }
    metadata.generation = static_cast<std::uint32_t>(generation);
    const auto role = read_field(body, offset);
    bool known_role = false;
    for (const auto candidate :
         {DatasetRole::training, DatasetRole::validation, DatasetRole::benchmark, DatasetRole::league_eval}) {
        if (role_field(candidate) == role) {
            metadata.role = candidate;
            known_role = true;
        }
    }
    if (!known_role) {
        reject("invalid dataset role");
    }
    for (auto count = read_number(body, offset); count > 0; --count) {
        manifest.parent_ids.push_back(read_field(body, offset));
    }
    for (auto count = read_number(body, offset); count > 0; --count) {
        DatasetShard shard;
        shard.name = read_field(body, offset);
        shard.sha256 = read_field(body, offset);
        shard.byte_size = read_number(body, offset);
        manifest.shards.push_back(std::move(shard));
    }
    for (auto count = read_number(body, offset); count > 0; --count) {
        DatasetGame game;
        game.game_id = read_field(body, offset);
        game.series_id = read_field(body, offset);
        game.content_sha256 = read_field(body, offset);
        game.source = read_field(body, offset);
        manifest.games.push_back(std::move(game));
    }
    if (offset != body.size()) {
        reject("trailing dataset manifest data");
    }
    validate_manifest(manifest);
    if (manifest.content_sha256 != compute_content_sha256(manifest)) {
        reject("dataset content hash mismatch");
    }
    return manifest;
}

// {
//   責務: [manifest_path: 検証済みIDをmanifestのfile名にする],
//   引数: [directory: 保存先] [id: Dataset ID],
//   戻り値: [path: 対応file]
// }
std::filesystem::path manifest_path(const std::filesystem::path& directory, const std::string& id) {
    if (!detail::valid_id(id)) {
        reject("invalid dataset id");
    }
    return directory / (id + ".manifest");
}

// {
//   責務: [load: 系譜を確認せず1件のmanifestを読む],
//   引数: [directory: 保存先] [id: Dataset ID],
//   戻り値: [manifest: 存在する場合の内容]
// }
std::optional<DatasetManifest> load(const std::filesystem::path& directory, const std::string& id) {
    const auto path = manifest_path(directory, id);
    if (!std::filesystem::exists(std::filesystem::symlink_status(path))) {
        return std::nullopt;
    }
    auto manifest = decode(detail::read_file(path, kMaxManifestBytes));
    if (manifest.metadata.dataset_id != id) {
        reject("manifest filename and content mismatch");
    }
    return manifest;
}

// {
//   責務: [Lineage: 祖先全体から得た出所と直接の親の最大世代を保持する],
//   フィールド: [origins: 元の出所の集合] [generation: 期待する世代]
// }
struct Lineage {
    std::set<std::string> origins;
    std::uint32_t generation = 0;
};

// {
//   責務: [check_lineage: v1・v2が混在する祖先DAGを辿り、欠落・循環・用途混在を拒否する],
//   引数: [directory: 保存先] [manifest: 子],
//   戻り値: [lineage: 出所と期待する世代]
// }
Lineage check_lineage(const std::filesystem::path& directory, const DatasetManifest& manifest) {
    const DatasetRegistry legacy(directory);
    Lineage lineage;
    std::set<std::string> visited;
    std::vector<std::string> pending = manifest.parent_ids;
    const auto direct = manifest.parent_ids.size();
    for (std::size_t index = 0; index < pending.size(); ++index) {
        const std::string id = pending[index];
        const auto parent = load(directory, id);
        const auto old = parent ? std::nullopt : legacy.get(id);
        if (!parent && !old) {
            reject("missing parent dataset: " + id);
        }
        const auto& metadata = parent ? parent->metadata : *old;
        if (metadata.role != manifest.metadata.role) {
            reject("lineage crosses dataset roles through: " + id);
        }
        if (id == manifest.metadata.dataset_id) {
            reject("cyclic dataset lineage");
        }
        if (index < direct) {
            if (metadata.generation == std::numeric_limits<std::uint32_t>::max()) {
                reject("dataset generation overflow");
            }
            lineage.generation = std::max(lineage.generation, metadata.generation + 1);
        }
        if (!visited.insert(id).second) {
            continue;
        }
        if (parent) {
            for (const auto& game : parent->games) {
                lineage.origins.insert(game.source);
            }
            pending.insert(pending.end(), parent->parent_ids.begin(), parent->parent_ids.end());
        } else if (!old->parent_dataset_id.empty()) {
            pending.push_back(old->parent_dataset_id);
        } else {
            lineage.origins.insert(old->source_type);
        }
    }
    return lineage;
}

// {
//   責務: [check_generation: 世代が直接の親の最大世代+1（親なしは0）か確認する],
//   引数: [manifest: 対象] [lineage: 祖先の情報],
//   戻り値: []
// }
void check_generation(const DatasetManifest& manifest, const Lineage& lineage) {
    if (manifest.metadata.generation != lineage.generation) {
        reject("invalid dataset generation");
    }
}

// {
//   責務: [Keys: 漏洩を判定する識別子の集合を保持する],
//   フィールド: [shards: shard hash] [games: 対局ID] [series: 連戦ID] [contents: 対局内容hash]
// }
struct Keys {
    std::set<std::string> shards;
    std::set<std::string> games;
    std::set<std::string> series;
    std::set<std::string> contents;

    // {
    //   責務: [add: manifestの識別子を集合へ加える],
    //   引数: [manifest: 対象],
    //   戻り値: []
    // }
    void add(const DatasetManifest& manifest) {
        for (const auto& shard : manifest.shards) {
            shards.insert(shard.sha256);
        }
        for (const auto& game : manifest.games) {
            games.insert(game.game_id);
            series.insert(game.series_id);
            contents.insert(game.content_sha256);
        }
    }

    // {
    //   責務: [require_disjoint: 別用途のmanifestと識別子が重ならないことを確認する],
    //   引数: [other: 比較対象],
    //   戻り値: []
    // }
    void require_disjoint(const DatasetManifest& other) const {
        const auto& id = other.metadata.dataset_id;
        for (const auto& shard : other.shards) {
            if (shards.contains(shard.sha256)) {
                reject("data leak: shared shard with " + id);
            }
        }
        for (const auto& game : other.games) {
            if (games.contains(game.game_id) || series.contains(game.series_id) ||
                contents.contains(game.content_sha256)) {
                reject("data leak: shared game or series with " + id);
            }
        }
    }
};

// {
//   責務: [check_shards: 実ファイルのsizeとhashがmanifestと一致するか確認する],
//   引数: [manifest: 対象] [data_directory: 置き場所],
//   戻り値: []
// }
void check_shards(const DatasetManifest& manifest, const std::filesystem::path& data_directory) {
    for (const auto& shard : manifest.shards) {
        const auto path = data_directory / shard.name;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path)) ||
            std::filesystem::file_size(path) != shard.byte_size ||
            sha256_hex(detail::read_file(path, kMaxShardBytes)) != shard.sha256) {
            reject("shard does not match manifest: " + shard.name);
        }
    }
}

// {
//   責務: [require_manifest: 検査できる内容情報を持つIDだけを受け付ける],
//   引数: [registry: 検索先] [id: Dataset ID],
//   戻り値: [manifest: 内容],
//   エラー: [v1だけのIDや未登録IDは検査できないためstd::invalid_argument]
// }
DatasetManifest require_manifest(const ManifestRegistry& registry, const std::string& id) {
    auto manifest = registry.get(id);
    if (!manifest) {
        reject("no content manifest, cannot verify: " + id);
    }
    return std::move(*manifest);
}

} // namespace

// {
//   責務: [game_content_sha256: 開始局面と手順を改行と空白で連結してhash化する],
//   引数: [start_position: 開始局面] [moves: 手順],
//   戻り値: [hash: SHA-256]
// }
std::string game_content_sha256(const std::string& start_position, const std::vector<std::string>& moves) {
    if (!detail::valid_text(start_position, true)) {
        reject("invalid start position");
    }
    std::string canonical = start_position + '\n';
    for (const auto& move : moves) {
        if (!detail::valid_text(move, true) || move.find(' ') != std::string::npos) {
            reject("invalid move");
        }
        canonical += move + ' ';
    }
    return sha256_hex(canonical);
}

// {
//   責務: [ManifestRegistry: 保存先を作る],
//   引数: [directory: 保存先] [hook: 中断試験用の通知],
//   戻り値: [registry: 利用可能なregistry]
// }
ManifestRegistry::ManifestRegistry(std::filesystem::path directory, std::function<void(PublishStage)> hook)
    : directory_(std::move(directory)), hook_(std::move(hook)) {
    if (directory_.empty()) {
        reject("empty dataset registry directory");
    }
    std::filesystem::create_directories(directory_);
}

// {
//   責務: [publish: shard照合後、排他の下で既存全manifestと照合して公開する],
//   引数: [manifest: 公開内容] [data_directory: shardの置き場所],
//   戻り値: [published: 新規公開ならtrue]
// }
bool ManifestRegistry::publish(const DatasetManifest& manifest, const std::filesystem::path& data_directory) {
    validate_manifest(manifest);
    const auto& metadata = manifest.metadata;
    const auto destination = manifest_path(directory_, metadata.dataset_id);
    // shardの読み取りは時間がかかるためlockの外で行う
    check_shards(manifest, data_directory);
    auto published = manifest;
    published.content_sha256 = compute_content_sha256(manifest);
    const auto record = encode(published);
    if (record.size() > kMaxManifestBytes) {
        reject("dataset manifest too large");
    }

    const detail::RegistryLock lock(directory_);
    detail::recover_temporaries(directory_);
    if (get(metadata.dataset_id)) {
        // 前回rename直後に中断した場合に備えて、directoryを同期し直す
        detail::sync_directory(directory_);
        return false;
    }
    const auto lineage = check_lineage(directory_, manifest);
    check_generation(manifest, lineage);
    // v1から移行する場合は、出自と系譜を変えずに内容だけを追加する
    if (const auto old = DatasetRegistry(directory_).get(metadata.dataset_id)) {
        const auto parents = old->parent_dataset_id.empty() ? std::vector<std::string>{}
                                                            : std::vector<std::string>{old->parent_dataset_id};
        if (parents != manifest.parent_ids || old->source_type != metadata.source_type ||
            old->generator_model_id != metadata.generator_model_id ||
            old->generator_model_version != metadata.generator_model_version ||
            old->opponent_model_id != metadata.opponent_model_id ||
            old->opponent_model_version != metadata.opponent_model_version || old->generation != metadata.generation ||
            old->search_config_hash != metadata.search_config_hash ||
            old->training_config_hash != metadata.training_config_hash || old->created_at != metadata.created_at ||
            old->license != metadata.license || old->role != metadata.role) {
            reject("manifest differs from the existing v1 record");
        }
    }
    Keys keys;
    keys.add(manifest);
    std::map<std::string, std::string> sources;
    for (const auto& game : manifest.games) {
        if (metadata.source_type == "derived" && !lineage.origins.contains(game.source)) {
            reject("game source is not present in any ancestor");
        }
        if (!sources.emplace(game.content_sha256, game.source).second &&
            sources.at(game.content_sha256) != game.source) {
            reject("same game content declared with different sources");
        }
    }
    for (const auto& other : list()) {
        if (other.content_sha256 == published.content_sha256) {
            reject("same content is already published as " + other.metadata.dataset_id);
        }
        if (other.metadata.role != metadata.role) {
            keys.require_disjoint(other);
        }
        for (const auto& game : other.games) {
            const auto found = sources.find(game.content_sha256);
            if (found != sources.end() && found->second != game.source) {
                reject("game source differs from " + other.metadata.dataset_id);
            }
        }
    }
    std::function<void(detail::WriteStage)> notify;
    if (hook_) {
        notify = [this](detail::WriteStage stage) { hook_(static_cast<PublishStage>(stage)); };
    }
    detail::publish_file(destination, record, notify);
    return true;
}

// {
//   責務: [get: 1件のmanifestと祖先DAGを照合する],
//   引数: [dataset_id: 対象ID],
//   戻り値: [manifest: 存在する場合の内容]
// }
std::optional<DatasetManifest> ManifestRegistry::get(const std::string& dataset_id) const {
    auto manifest = load(directory_, dataset_id);
    if (manifest) {
        check_generation(*manifest, check_lineage(directory_, *manifest));
    }
    return manifest;
}

// {
//   責務: [list: manifestを読みID順に返す],
//   戻り値: [manifests: 公開済み一覧]
// }
std::vector<DatasetManifest> ManifestRegistry::list() const {
    std::vector<std::string> ids;
    for (const auto& entry : std::filesystem::directory_iterator(directory_)) {
        if (entry.path().extension() == ".manifest") {
            ids.push_back(entry.path().stem().string());
        }
    }
    std::sort(ids.begin(), ids.end());
    std::vector<DatasetManifest> result;
    for (const auto& id : ids) {
        if (auto manifest = load(directory_, id)) {
            result.push_back(std::move(*manifest));
        }
    }
    return result;
}

// {
//   責務: [verify_shards: 公開済みmanifestとデータ本体を照合する],
//   引数: [dataset_id: 対象ID] [data_directory: 置き場所],
//   戻り値: []
// }
void ManifestRegistry::verify_shards(const std::string& dataset_id, const std::filesystem::path& data_directory) const {
    check_shards(require_manifest(*this, dataset_id), data_directory);
}

// {
//   責務: [verify_separation: 学習側と評価側の用途と識別子の分離を確認する],
//   引数: [training_ids: 学習側] [evaluation_ids: 評価側],
//   戻り値: []
// }
void ManifestRegistry::verify_separation(const std::vector<std::string>& training_ids,
                                         const std::vector<std::string>& evaluation_ids) const {
    if (training_ids.empty() || evaluation_ids.empty()) {
        reject("separation check needs both training and evaluation datasets");
    }
    Keys keys;
    for (const auto& id : training_ids) {
        const auto manifest = require_manifest(*this, id);
        if (manifest.metadata.role != DatasetRole::training) {
            reject("not a training dataset: " + id);
        }
        keys.add(manifest);
    }
    for (const auto& id : evaluation_ids) {
        const auto manifest = require_manifest(*this, id);
        if (manifest.metadata.role == DatasetRole::training) {
            reject("training dataset used for evaluation: " + id);
        }
        keys.require_disjoint(manifest);
    }
}

// {
//   責務: [verify_source_quota: 内容hashで重複を除いた対局の出所比率を上限と比べる],
//   引数: [dataset_ids: 一緒に使うID] [quotas: 上限],
//   戻り値: []
// }
void ManifestRegistry::verify_source_quota(const std::vector<std::string>& dataset_ids,
                                           const std::vector<SourceQuota>& quotas) const {
    if (dataset_ids.empty()) {
        reject("no dataset for source quota");
    }
    std::set<std::string> seen_sources;
    for (const auto& quota : quotas) {
        if (!is_source(quota.source) || quota.max_permille > 1000 || !seen_sources.insert(quota.source).second) {
            reject("invalid source quota");
        }
    }
    std::map<std::string, std::string> games;
    for (const auto& id : dataset_ids) {
        for (const auto& game : require_manifest(*this, id).games) {
            games.emplace(game.content_sha256, game.source);
        }
    }
    for (const auto& quota : quotas) {
        const auto count = static_cast<std::uint64_t>(std::count_if(
            games.begin(), games.end(), [&quota](const auto& game) { return game.second == quota.source; }));
        if (count * 1000 > static_cast<std::uint64_t>(quota.max_permille) * games.size()) {
            reject("source quota exceeded: " + quota.source);
        }
    }
}

} // namespace kadoka::dataset
