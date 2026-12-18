#pragma once

#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/preset_checkpoint/preset_checkpoint_store.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::preset_checkpoint {

// {
//   責務: [PresetRegistryEntry: 登録した Preset の manifest と config の hash を保持する],
//   フィールド: [manifest: 検査済みの manifest] [config_hash: config の hash（Training Checkpoint v1 の training_config_hash と一致させる）]
// }
struct PresetRegistryEntry {
    kadoka::shogi::ai_package::PresetManifest manifest;
    std::string config_hash;
};

// {
//   責務: [PresetRegistry: Preset を ID で登録・検索し、origin ごとの保存先の規則で checkpoint store を開く（PRESET_CONTRACT_V1）],
//   フィールド: [entries_: Preset ID から登録内容への表],
//   補足: [公式 AI の ID とは別の名前空間。同じ ID の二重登録は拒否する]
// }
class PresetRegistry {
  public:
    // {
    //   責務: [register_preset: manifest を検査して登録する],
    //   引数: [manifest: 登録する manifest] [config_hash: config の hash（空でない）]
    //   エラー: [検査に失敗、hash が空、ID が重複したら std::invalid_argument]
    // }
    void register_preset(const kadoka::shogi::ai_package::PresetManifest& manifest, const std::string& config_hash);

    // {
    //   責務: [find: ID で登録内容を探す],
    //   引数: [id: Preset の ID]
    //   戻り値: [登録内容。無ければ nullptr]
    // }
    const PresetRegistryEntry* find(const std::string& id) const;

    // {
    //   責務: [ids_for_game: 指定のゲームに対応する Preset の ID を昇順で返す],
    //   引数: [game: ゲーム名]
    //   戻り値: [ID の一覧]
    // }
    std::vector<std::string> ids_for_game(const std::string& game) const;

    // {
    //   責務: [open_store: 登録済みの Preset の checkpoint store を、origin の規則に従って開く],
    //   引数: [id: Preset の ID] [root: 保存先の root] [origin: official / official_reference / user] [ai_id: 公式 AI の ID（origin が official の時だけ使う）] [lineage: 系統番号]
    //   戻り値: [開いた store],
    //   エラー: [ID が未登録なら std::invalid_argument。名前空間の違反は PresetCheckpointStore が PresetCheckpointError で拒否する]
    // }
    PresetCheckpointStore open_store(const std::string& id, const std::filesystem::path& root, PresetOrigin origin,
                                     const std::string& ai_id = "", std::uint64_t lineage = 1) const;

    // {
    //   責務: [serialize: 登録内容を ID 順の行形式（kadoka.preset_registry.v1）にする],
    //   戻り値: [文字列。行は「ID・版・種類・学習・対応ゲーム（,区切り）・config hash」のタブ区切り]
    // }
    std::string serialize() const;

  private:
    std::map<std::string, PresetRegistryEntry> entries_;
};

} // namespace kadoka::shogi::preset_checkpoint
