#include "kadoka/trap_nezumi/league_registration.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::trap {

best::Participant official_trap_nezumi_participant() {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "trap_nezumi";
    participant.layer = best::LayerType::raw;
    participant.model_id = "trap-nezumi-om";
    participant.model_version = "trap-nezumi-om-v1";
    // 下の3つは、補足に書いた文字列の sha256（#307 の仮値）
    participant.search_config_hash = "sha256:56aab79db1f16d27c4268aeb50e913f21acc02a9405a45439064935bc93b5dc3";
    participant.orchestrator_config_hash = "sha256:7eae22e85c8b0bf7e15f00955368a5a077656284f7998120f94d292184d5b889";
    participant.time_control_config_hash = "sha256:4d5d32f77945cf5dea4db16820b0a56db2fd8b1d76cddea0bb53396a9e723a1f";

    const std::vector<std::string> errors = best::validate_participant(participant);
    if (!errors.empty()) {
        throw std::invalid_argument("トラップネズミの登録情報が不正です: " + errors.front());
    }
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::trap
