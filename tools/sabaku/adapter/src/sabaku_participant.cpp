#include "kadoka/sabaku/sabaku_participant.hpp"

namespace kadoka::sabaku {

// {
//   責務: [make_sabaku_participant: 設定から砂漠のおてんば姫の Participant を作り、ID を生成して返す],
//   処理: [1: kind を experimental、family を sabaku、layer を integrated にする] [2: 各設定 map の hash を計算する]
//         [3: 各 hash と model を写す] [4: participant_id で ID を生成する],
//   引数: [config: 個体の設定],
//   戻り値: [participant: ID を含む有効な個体],
//   副作用: [なし],
//   エラー: [設定や hash が不正なら invalid_argument]
// }
best::Participant make_sabaku_participant(const SabakuParticipantConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "sabaku";
    participant.layer = best::LayerType::integrated;
    participant.model_id = config.model_id;
    participant.model_version = config.model_version;
    participant.search_config_hash = best::compute_config_hash(config.search_config);
    participant.orchestrator_config_hash = best::compute_config_hash(config.orchestrator_config);
    participant.time_control_config_hash = best::compute_config_hash(config.time_control_config);
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [register_sabaku_participant: 砂漠のおてんば姫の個体を Registry へ登録する],
//   処理: [1: make_sabaku_participant で個体を作る] [2: Registry へ登録する],
//   引数: [registry: 登録先] [config: 個体の設定],
//   戻り値: [],
//   副作用: [registry へ個体を追加する],
//   エラー: [不正な個体や重複 ID は registry の register_participant と同じ例外]
// }
void register_sabaku_participant(best::ParticipantRegistry& registry, const SabakuParticipantConfig& config) {
    registry.register_participant(make_sabaku_participant(config));
}

} // namespace kadoka::sabaku
