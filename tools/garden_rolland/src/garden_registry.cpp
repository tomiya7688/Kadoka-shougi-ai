#include "kadoka/garden/garden_registry.hpp"

#include <string>

namespace kadoka::shogi::garden {

/*
{
  "責務": { "make_garden_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": { "config": "個体の機能と閾値", "id": "個体 ID に使う名前" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_garden_participant(const GardenEngineConfig& config, std::string_view id) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(id);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(id);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"features", std::to_string(config.features)},
        {"territory_threshold", std::to_string(config.territory_threshold)},
        {"book_min_confidence", std::to_string(config.book_min_confidence)},
        {"repetition", "core_adjudicate_repetition"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "one_ply"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "make_pure_garden_participant": "Pure/Reference の個体を作る" },
  "引数": { "variant": "個体の種類" },
  "戻り値": { "participant": "Pure/Reference の個体" }
}
*/
best::Participant make_pure_garden_participant(PureVariant variant) {
    return make_garden_participant(pure_variant_config(variant), pure_variant_id(variant));
}

/*
{
  "責務": { "register_garden_participants": "空中庭園ロールランドと Pure/Reference の個体を共通 ParticipantRegistry へ登録する" },
  "処理": ["本体の個体を 1 件、Pure/Reference を 6 件、順に登録する"],
  "引数": { "registry": "登録先の共通 Registry", "config": "本体の機能と閾値" },
  "戻り値": { "participants": "登録した個体の列（本体が先頭）" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
std::vector<best::Participant> register_garden_participants(best::ParticipantRegistry& registry,
                                                            const GardenEngineConfig& config) {
    std::vector<best::Participant> participants;
    participants.push_back(make_garden_participant(config, kGardenRegistryId));
    for (const PureVariant variant :
         {PureVariant::KakugawariKoshikakeginBookV1, PureVariant::TempoGeometryV1, PureVariant::WaitingMoveGraphV1,
          PureVariant::BishopDropGeometryV1, PureVariant::KoshikakeginAttackGateV1, PureVariant::ResearchFrontierV1}) {
        participants.push_back(make_pure_garden_participant(variant));
    }
    for (const best::Participant& participant : participants) {
        registry.register_participant(participant);
    }
    return participants;
}

} /* namespace kadoka::shogi::garden */
