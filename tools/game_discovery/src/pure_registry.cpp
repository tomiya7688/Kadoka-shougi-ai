#include "kadoka/game_discovery/pure_registry.hpp"

#include <array>
#include <stdexcept>

namespace kadoka::game_discovery {
namespace {

/* {
  "責務": {"kEntries": "Pure/Reference の登録表"},
  "補足": ["規則モデルは TabularRuleModel。Active は学習と評価の両方で情報利得を重視し、Planner は評価時に既知の規則を優先する"]
} */
constexpr std::array<PureDiscoveryEntry, 2> kEntries{{
    {"pure_rule_belief_planner_v1", "Tomiya pure Rule Belief Planner AI", DiscoveryMode::Training,
     DiscoveryMode::Tournament},
    {"pure_active_rule_discovery_v1", "Tomiya pure Active Rule Discovery AI", DiscoveryMode::Training,
     DiscoveryMode::Training},
}};

} // namespace

std::span<const PureDiscoveryEntry> pure_discovery_entries() noexcept {
    return kEntries;
}

EpisodeOptions pure_discovery_options(std::string_view id, EvaluationPhase phase, std::uint64_t max_interactions) {
    for (const PureDiscoveryEntry& entry : kEntries) {
        if (entry.id == id) {
            const DiscoveryMode mode = phase == EvaluationPhase::Frozen ? entry.evaluation_mode : entry.training_mode;
            return {mode, phase, max_interactions, std::string(entry.id)};
        }
    }
    throw std::invalid_argument("未登録の Pure/Reference の機械名です");
}

} // namespace kadoka::game_discovery
