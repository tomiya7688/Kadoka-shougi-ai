#include "kadoka/tsumeru/participant.hpp"

#include <map>
#include <stdexcept>
#include <string>

namespace kadoka::tsumeru {

// {
//   責務: [make_tsumeru_participant: つめるやつの現在の設定から、共通 Registry へ登録する参加者情報を作る],
//   処理: [
//     1: 系統 classical・層 raw・family tsumeru_yatsu・model none/v1 を設定する,
//     2: 探索設定 hash を node_budget・depth_limit・version の map から計算する,
//     3: 統合層と時間制御の設定 hash を固定の設定名の map から計算する,
//     4: participant_id で ID を計算し、検証を通してから返す
//   ],
//   引数: [config: 詰み証明の予算と版番号を持つ現在の設定]
//   戻り値: [ID つきの Participant]
//   エラー: [std::invalid_argument: 参加者情報が検証を通らない場合]
// }
best::Participant make_tsumeru_participant(const TuningConfig& config) {
    const std::map<std::string, std::string> search = {
        {"node_budget", std::to_string(config.node_budget)},
        {"depth_limit", std::to_string(config.depth_limit)},
        {"version", std::to_string(config.version)},
    };
    const std::map<std::string, std::string> orchestrator = {{"stage", "mate_proof_v1"}};
    const std::map<std::string, std::string> time_control = {{"policy", "fixed_node_budget"}};

    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "tsumeru_yatsu";
    participant.layer = best::LayerType::raw;
    participant.model_id = "none";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(search);
    participant.orchestrator_config_hash = best::compute_config_hash(orchestrator);
    participant.time_control_config_hash = best::compute_config_hash(time_control);

    const auto errors = best::validate_participant(participant);
    if (!errors.empty())
        throw std::invalid_argument("invalid tsumeru participant: " + errors.front());
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::tsumeru
