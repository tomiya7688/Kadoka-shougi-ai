#include "kadoka/kirari_policy/kirari_participant.hpp"

#include <string>

namespace kadoka::shogi::kirari {

namespace {

/*
{
  "責務": { "selection_name": "着手選択の方式を設定 hash 用の固定名にする" },
  "引数": { "selection": "着手選択の方式" },
  "戻り値": { "name": "argmax または sample_topk" }
}
*/
std::string selection_name(KirariSelection selection) {
    return selection == KirariSelection::Argmax ? "argmax" : "sample_topk";
}

} // namespace

/*
{
  "責務": { "make_kirari_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id を kirari_policy にし、種別 classical・層 raw にする",
    "設定の全項目を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
kadoka::best::Participant make_kirari_participant(const KirariPolicyConfig& config) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = std::string(kKirariRegistryId);
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = std::string(kKirariRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(config.seed)},
        {"history_length", std::to_string(config.history_length)},
        {"hidden_dim", std::to_string(config.hidden_dim)},
        {"init_scale", std::to_string(config.init_scale)},
        {"selection", selection_name(config.selection)},
        {"top_k", std::to_string(config.top_k)},
        {"temperature", std::to_string(config.temperature)},
        {"intuition_margin", std::to_string(config.intuition_margin)},
        {"weights", "seeded_untrained"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "policy_only_no_budget"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_kirari_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
kadoka::best::Participant register_kirari_participant(kadoka::best::ParticipantRegistry& registry,
                                                      const KirariPolicyConfig& config) {
    kadoka::best::Participant participant = make_kirari_participant(config);
    registry.register_participant(participant);
    return participant;
}

} // namespace kadoka::shogi::kirari
