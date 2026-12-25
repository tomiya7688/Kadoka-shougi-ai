#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <string>
#include <vector>

namespace kadoka::best {

// {
//   責務: [YukiPoolEntry: 公式ユキムラのAI Pool登録記録（重みのsha256と各設定hash）を保持する。重みの計算本体は含まない（#517）]
//   フィールド: [weight_sha256: 重みファイルのsha256:<64桁小文字hex> / search_config_hash: 探索設定のconfig hash / orchestrator_config_hash: orchestrator設定のconfig hash / time_control_config_hash: 時間制御設定のconfig hash]
//   補足: [学習済み重み（#517 の依存先）が main に無いため、値は呼出し側が与える。既定の値は持たない]
// }
struct YukiPoolEntry {
    std::string weight_sha256;
    std::string search_config_hash;
    std::string orchestrator_config_hash;
    std::string time_control_config_hash;
};

// {
//   責務: [yuki_model_version: 重みのsha256から個体のmodel_version（ASCII token）を決める]
//   引数: [weight_sha256: sha256:<hex>形式の重みhash]
//   戻り値: [sha256-<hex>形式のmodel_version。':' はtokenに使えないため '-' に置き換える]
//   処理: [1: 形式を検査する 2: 接頭辞 sha256: を sha256- に置き換える]
//   エラー: [形式が不正なら std::invalid_argument]
// }
[[nodiscard]] std::string yuki_model_version(const std::string& weight_sha256);

// {
//   責務: [validate_yuki_pool_entry: 登録記録が公式ユキムラの個体として登録可能かを検査する]
//   引数: [entry: 検査する登録記録]
//   戻り値: [問題がなければ空、それ以外は人間向けエラー一覧]
//   処理: [1: 重みhashの形式を検査する 2: 形式が正しい時だけ個体化してvalidate_participantで検査する]
// }
[[nodiscard]] std::vector<std::string> validate_yuki_pool_entry(const YukiPoolEntry& entry);

// {
//   責務: [make_yuki_participant: 登録記録から公式ユキムラの競技個体（ID付き）を作る]
//   引数: [entry: 登録記録]
//   戻り値: [kind=experimental、family=yuki、layer=full、model_id=official.yuki の個体。IDはparticipant_idで生成済み]
//   処理: [1: 登録記録を検証する 2: 固定の系統情報と重み由来のmodel_versionを設定する 3: participant_idでIDを生成する]
//   エラー: [登録記録が不正なら std::invalid_argument]
// }
[[nodiscard]] Participant make_yuki_participant(const YukiPoolEntry& entry);

// {
//   責務: [register_yuki_participant: 登録記録から作った個体をParticipantRegistryへ登録する]
//   引数: [registry: 登録先 / entry: 登録記録]
//   戻り値: [登録した個体のParticipantId]
//   処理: [1: make_yuki_participantで個体を作る 2: register_participantで登録する]
//   副作用: [registryに個体を1件追加する]
//   エラー: [不正な登録記録、または同じIDの登録済みは std::invalid_argument]
// }
ParticipantId register_yuki_participant(ParticipantRegistry& registry, const YukiPoolEntry& entry);

} // namespace kadoka::best
