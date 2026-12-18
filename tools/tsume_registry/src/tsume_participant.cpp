#include "kadoka/tsume/tsume_participant.hpp"

#include <string>

namespace kadoka::tsume_registry {

/*
{
  "責務": { "make_tsume_participant": "tsumeru の設定から ParticipantRegistry へ登録する個体を作る（#196）" },
  "処理": [
    "探索設定（手数・予算・王手限定の有無）を設定 map にして search_config_hash を作る",
    "手順（詰み証明→寄せ評価）と時間管理（ノード上限）の設定 map からそれぞれ hash を作る",
    "学習を使わないので model_id は none、層は raw にする",
    "participant_id で ID を作り、個体を返す"
  ],
  "引数": { "limits": "tsumeru の詰み証明の探索範囲と予算" },
  "戻り値": { "participant": "検証済みの登録用の個体" }
}
*/
kadoka::best::Participant make_tsume_participant(const kadoka::shogi::tsume::TsumeLimits& limits) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = "tsumeru";
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "none";
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"max_attacker_moves", std::to_string(limits.max_attacker_moves)},
        {"node_budget", std::to_string(limits.node_budget)},
        {"checks_only", limits.checks_only ? "1" : "0"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({
        {"mode", "tsume_then_attack_score"},
    });
    participant.time_control_config_hash = kadoka::best::compute_config_hash({
        {"limit", "node_limit"},
    });
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::tsume_registry
