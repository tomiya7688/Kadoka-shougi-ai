#include "kadoka/doors/doors_league.hpp"

#include "kadoka/doors/doors_input.hpp"

#include <map>
#include <string>

namespace kadoka::shogi::doors {

namespace {

/*
{
  "責務": { "mode_registry_id": "運用形態を Registry ID へ写す" },
  "引数": { "mode": "運用形態" },
  "戻り値": { "id": "Registry ID" }
}
*/
std::string_view mode_registry_id(DoorsMode mode) {
    return mode == DoorsMode::DirectPolicy ? kDoorsDirectRegistryId : kDoorsSearchRegistryId;
}

} // namespace

/*
{
  "責務": { "make_doors_participant": "設定から ParticipantRegistry に登録する参加個体を作る" },
  "引数": { "config": "参加個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" }
}
*/
best::Participant make_doors_participant(const DoorsParticipantConfig& config) {
    const std::string family(mode_registry_id(config.mode));
    const std::string preset(preset_name(config.preset));
    const DoorsNetworkConfig network = preset_config(config.preset);

    best::Participant participant;
    // 学習が未実装のため未学習の重みを使う。実力を主張しない種別にする（#320）
    participant.kind = best::ParticipantKind::experimental;
    participant.family = family;
    participant.layer = best::LayerType::raw;
    participant.model_id = family + "_" + preset;
    participant.model_version = "v1-untrained";

    std::map<std::string, std::string> search_config{
        {"preset", preset},
        {"hidden_width", std::to_string(network.hidden_width)},
        {"trunk_depth", std::to_string(network.trunk_depth)},
        {"seed", std::to_string(config.seed)},
        {"input_dim", std::to_string(kDoorsInputDim)},
        {"policy_dim", std::to_string(kPolicyDim)},
        {"input", "low_level_board_hands_turn"},
        {"handcrafted_features", "none"},
    };
    if (config.mode == DoorsMode::PolicyValueSearch) {
        search_config["node_limit"] = std::to_string(config.node_limit);
        search_config["search"] = "one_ply_policy_prior_value";
    } else {
        search_config["search"] = "none";
    }
    participant.search_config_hash = best::compute_config_hash(search_config);
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_none"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_doors_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_doors_participant(best::ParticipantRegistry& registry,
                                             const DoorsParticipantConfig& config) {
    best::Participant participant = make_doors_participant(config);
    registry.register_participant(participant);
    return participant;
}

} // namespace kadoka::shogi::doors
