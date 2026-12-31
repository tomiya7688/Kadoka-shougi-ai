#include "kadoka/random_family/random_family_registry.hpp"

#include <map>
#include <string>

namespace kadoka::random_family {

/* {"責務": "registrable_families: Registry へ登録する対象の方式（R0〜R12）を、定義順に返す", "引数": {}, "戻り値": {"families": "R0〜R12 の方式の列"}} */
std::vector<Family> registrable_families() {
    return {
        Family::Uniform,
        Family::RandomAvoid,
        Family::Softmax,
        Family::TopK,
        Family::EpsilonGreedy,
        Family::RankRandom,
        Family::ConfidenceRandom,
        Family::PhaseRandom,
        Family::SearchBudgetRandom,
        Family::EvaluatorMix,
        Family::Persona,
        Family::OpeningRandom,
        Family::BranchRandom,
    };
}

/* {"責務": "make_random_family_participant: 設定から ParticipantRegistry に登録する競技個体を作る", "引数": {"config": "方式と全パラメータ"}, "戻り値": {"participant": "config hash と ID を設定した個体"}} */
best::Participant make_random_family_participant(const RandomFamilyConfig& config) {
    /* 設定の検証を選択器に任せる（範囲外は invalid_argument）。 */
    const RandomFamilySelector selector(config);
    const RandomFamilyConfig& checked = selector.config();

    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(family_name(checked.family));
    participant.layer = best::LayerType::raw;
    participant.model_id = participant.family;
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(config_to_map(checked));
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    /* 時間制御は使わず、探索量は node_limit で決める（#323 の画面で扱う時間制御は後続）。 */
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/* {"責務": "register_random_family_participant: 個体を作って共通 ParticipantRegistry へ登録する", "引数": {"registry": "登録先の共通 Registry", "config": "方式と全パラメータ"}, "戻り値": {"participant": "登録した個体"}} */
best::Participant register_random_family_participant(best::ParticipantRegistry& registry,
                                                     const RandomFamilyConfig& config) {
    best::Participant participant = make_random_family_participant(config);
    registry.register_participant(participant);
    return participant;
}

} /* namespace kadoka::random_family */
