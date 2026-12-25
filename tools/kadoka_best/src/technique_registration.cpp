#include "kadoka/best/technique_registration.hpp"

#include "kadoka/ai_technique/contract.hpp"

#include <stdexcept>
#include <string_view>

namespace kadoka::best {

// {
//   責務: [to_participant: 手法の登録情報を共通Registryの競技個体へ変換する]
//   引数: [registration: 変換する手法の登録情報]
//   戻り値: [IDを設定済みの Participant]
//   処理: [1: technique_id を検査する / 2: 分類ごとに checkpoint の有無を検査する / 3: family・model を埋め、validate_participant と participant_id を使う]
//   エラー: [規則に反する場合は std::invalid_argument]
// }
Participant to_participant(const TechniqueRegistration& registration) {
    if (!ai_technique::is_valid_technique_id(registration.technique_id)) {
        throw std::invalid_argument("technique_id must be family.technique@version");
    }
    const bool learning = registration.technique_class == TechniqueClass::learning;
    const bool has_checkpoint = !registration.checkpoint_id.empty() || !registration.checkpoint_version.empty();
    if (learning && (registration.checkpoint_id.empty() || registration.checkpoint_version.empty())) {
        throw std::invalid_argument("learning technique requires checkpoint_id and checkpoint_version");
    }
    if (!learning && has_checkpoint) {
        throw std::invalid_argument("pure and reference techniques must not have a checkpoint");
    }

    // 技法の識別子 family.technique@version を分解する。Pure・Reference は手法の識別子をモデル参照に使う。
    const std::string_view id = registration.technique_id;
    const std::size_t at = id.find('@');
    const std::string_view name = id.substr(0, at);
    const std::string_view version = id.substr(at + 1);
    const std::size_t dot = name.find('.');

    Participant participant;
    participant.family = std::string(name.substr(0, dot));
    participant.kind = learning ? ParticipantKind::experimental : ParticipantKind::classical;
    participant.layer = registration.layer;
    participant.model_id = learning ? registration.checkpoint_id : std::string(name);
    participant.model_version = learning ? registration.checkpoint_version : std::string(version);
    participant.search_config_hash = registration.search_config_hash;
    participant.orchestrator_config_hash = registration.orchestrator_config_hash;
    participant.time_control_config_hash = registration.time_control_config_hash;

    const auto errors = validate_participant(participant);
    if (!errors.empty()) {
        throw std::invalid_argument("invalid technique registration: " + errors.front());
    }
    participant.id = participant_id(participant);
    return participant;
}

// {
//   責務: [register_technique: 手法を共通Registryへ登録する]
//   引数: [registry: 登録先 / registration: 登録する手法の情報]
//   戻り値: [なし]
//   処理: [1: to_participant で変換する / 2: register_participant で登録する]
//   副作用: [registry に Participant を1件追加する]
// }
void register_technique(ParticipantRegistry& registry, const TechniqueRegistration& registration) {
    registry.register_participant(to_participant(registration));
}

} // namespace kadoka::best
