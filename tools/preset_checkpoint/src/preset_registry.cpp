#include "kadoka/preset_checkpoint/preset_registry.hpp"

#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::preset_checkpoint {
namespace {

// {
//   責務: [kind_name: PresetKind を文字列にする],
//   引数: [kind: 種類]
//   戻り値: [technique か official_reference]
// }
const char* kind_name(kadoka::shogi::ai_package::PresetKind kind) {
    return kind == kadoka::shogi::ai_package::PresetKind::technique ? "technique" : "official_reference";
}

// {
//   責務: [learning_name: LearningMode を文字列にする],
//   引数: [mode: 学習の扱い]
//   戻り値: [none・trainable・fixed のいずれか]
// }
const char* learning_name(kadoka::shogi::ai_package::LearningMode mode) {
    switch (mode) {
    case kadoka::shogi::ai_package::LearningMode::none:
        return "none";
    case kadoka::shogi::ai_package::LearningMode::trainable:
        return "trainable";
    case kadoka::shogi::ai_package::LearningMode::fixed:
        return "fixed";
    }
    return "unknown";
}

} // namespace

void PresetRegistry::register_preset(const kadoka::shogi::ai_package::PresetManifest& manifest,
                                     const std::string& config_hash) {
    const auto issues = kadoka::shogi::ai_package::validate_preset_manifest(manifest);
    if (!issues.empty()) {
        throw std::invalid_argument("Preset manifest の検査に失敗しました");
    }
    if (config_hash.empty()) {
        throw std::invalid_argument("config_hash が空です");
    }
    if (entries_.count(manifest.id) != 0) {
        throw std::invalid_argument("同じ ID の Preset が登録済みです: " + manifest.id);
    }
    entries_[manifest.id] = PresetRegistryEntry{manifest, config_hash};
}

const PresetRegistryEntry* PresetRegistry::find(const std::string& id) const {
    const auto it = entries_.find(id);
    return it == entries_.end() ? nullptr : &it->second;
}

std::vector<std::string> PresetRegistry::ids_for_game(const std::string& game) const {
    std::vector<std::string> ids;
    for (const auto& [id, entry] : entries_) {
        for (const std::string& g : entry.manifest.compatible_games) {
            if (g == game) {
                ids.push_back(id);
                break;
            }
        }
    }
    return ids;
}

PresetCheckpointStore PresetRegistry::open_store(const std::string& id, const std::filesystem::path& root,
                                                 PresetOrigin origin, const std::string& ai_id,
                                                 std::uint64_t lineage) const {
    const PresetRegistryEntry* entry = find(id);
    if (entry == nullptr) {
        throw std::invalid_argument("未登録の Preset: " + id);
    }
    return PresetCheckpointStore(root, entry->manifest, entry->config_hash, origin, ai_id, lineage);
}

std::string PresetRegistry::serialize() const {
    std::ostringstream out;
    out << "kadoka.preset_registry.v1\n";
    for (const auto& [id, entry] : entries_) {
        out << id << '\t' << entry.manifest.version << '\t' << kind_name(entry.manifest.kind) << '\t'
            << learning_name(entry.manifest.learning) << '\t';
        for (std::size_t i = 0; i < entry.manifest.compatible_games.size(); ++i) {
            out << (i == 0 ? "" : ",") << entry.manifest.compatible_games[i];
        }
        out << '\t' << entry.config_hash << '\n';
    }
    return out.str();
}

} // namespace kadoka::shogi::preset_checkpoint
