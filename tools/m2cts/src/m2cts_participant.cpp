#include "kadoka/m2cts/m2cts_participant.hpp"

#include <string>

namespace kadoka::shogi::m2cts {

/*
{
  "責務": { "make_m2cts_participant": "設定・bundle・Router から競技個体を作る" },
  "引数": { "config": "探索設定", "bundle_version": "bundle 版", "router_version": "Router 版" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_m2cts_participant(const M2ctsConfig& config, const std::string& bundle_version,
                                         const std::string& router_version) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kM2ctsRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kM2ctsRegistryId);
    participant.model_version = bundle_version;
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(config.seed)},
        {"playouts", std::to_string(config.playouts)},
        {"c_puct", std::to_string(config.c_puct)},
        {"fpu_reduction", std::to_string(config.fpu_reduction)},
        {"batch_size", std::to_string(config.batch_size)},
        {"mode", std::to_string(static_cast<int>(config.mode))},
        {"ambiguity_ratio", std::to_string(config.ambiguity_ratio)},
        {"min_extra_weight", std::to_string(config.min_extra_weight)},
        {"extra_gain_scale", std::to_string(config.extra_gain_scale)},
        {"extra_cost_weight", std::to_string(config.extra_cost_weight)},
        {"progress_plies", std::to_string(config.progress_plies)},
        {"bundle_version", bundle_version},
        {"router_version", router_version},
        {"backup", "root_view_calibrated_mean"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_m2cts_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "config": "探索設定", "bundle_version": "bundle 版", "router_version": "Router 版" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_m2cts_participant(best::ParticipantRegistry& registry, const M2ctsConfig& config,
                                             const std::string& bundle_version, const std::string& router_version) {
    best::Participant participant = make_m2cts_participant(config, bundle_version, router_version);
    registry.register_participant(participant);
    return participant;
}

} // namespace kadoka::shogi::m2cts
