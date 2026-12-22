#pragma once

// {
//   責務: [砂漠のおてんば姫（#304）段階2の Registry 登録を提供する。個体の種別・層・設定 hash を組み立て、ParticipantRegistry へ登録する],
//   依存: [kadoka_shogi_best_manifest（Participant・ParticipantRegistry・compute_config_hash・participant_id）]
// }

#include "kadoka/best/participant_registry.hpp"

#include <map>
#include <string>

namespace kadoka::sabaku {

// {
//   責務: [SabakuParticipantConfig: 砂漠のおてんば姫の個体を再現するための設定（モデル参照と各設定の map）を保持する],
//   フィールド: [model_id・model_version: モデル参照（空は不正）] [search_config: 探索設定の map]
//              [orchestrator_config: orchestrator 設定の map] [time_control_config: 時間制御設定の map]
// }
struct SabakuParticipantConfig {
    std::string model_id;
    std::string model_version;
    std::map<std::string, std::string> search_config;
    std::map<std::string, std::string> orchestrator_config;
    std::map<std::string, std::string> time_control_config;
};

// {
//   責務: [make_sabaku_participant: 設定から砂漠のおてんば姫の Participant を作り、ID を生成して返す],
//   処理: [1: kind を experimental、family を sabaku、layer を integrated にする] [2: 各設定 map の hash を計算する]
//         [3: 各 hash と model を写す] [4: participant_id で ID を生成する],
//   引数: [config: 個体の設定],
//   戻り値: [participant: ID を含む有効な個体],
//   副作用: [なし],
//   エラー: [設定や hash が不正なら invalid_argument]
// }
[[nodiscard]] best::Participant make_sabaku_participant(const SabakuParticipantConfig& config);

// {
//   責務: [register_sabaku_participant: 砂漠のおてんば姫の個体を Registry へ登録する],
//   処理: [1: make_sabaku_participant で個体を作る] [2: Registry へ登録する],
//   引数: [registry: 登録先] [config: 個体の設定],
//   戻り値: [],
//   副作用: [registry へ個体を追加する],
//   エラー: [不正な個体や重複 ID は registry の register_participant と同じ例外]
// }
void register_sabaku_participant(best::ParticipantRegistry& registry, const SabakuParticipantConfig& config);

} // namespace kadoka::sabaku
