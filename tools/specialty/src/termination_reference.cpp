#include "kadoka/specialty/termination_reference.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::specialty {

/* {"責務": "termination_reference_name: 機械名を返す（仕様は宣言を参照）"} */
std::string_view termination_reference_name(TerminationReferenceId id) {
    switch (id) {
    case TerminationReferenceId::TerminationProbability:
        return "pure_termination_probability_v1";
    case TerminationReferenceId::RemainingPliesMin:
        return "pure_remaining_plies_min_v1";
    case TerminationReferenceId::TerminalDensity:
        return "pure_terminal_density_v1";
    case TerminationReferenceId::Endability:
        return "pure_endability_v1";
    case TerminationReferenceId::BuzzerBeater:
        return "pure_buzzer_beater_v1";
    }
    throw std::invalid_argument("unknown termination reference id");
}

/* {"責務": "termination_reference_value: 探索の事実だけから値を求める（仕様は宣言を参照）"} */
double termination_reference_value(TerminationReferenceId id, const TerminationSearchResult& facts,
                                   std::uint32_t horizon_ply) {
    const SearchTerminationEvidence& e = facts.evidence;
    if (horizon_ply == 0 || e.searched_nodes == 0 || facts.terminal_within.empty())
        throw std::invalid_argument("termination reference needs a horizon and searched facts");
    const double horizon = static_cast<double>(horizon_ply);
    const double density = static_cast<double>(e.terminal_nodes) / static_cast<double>(e.searched_nodes);
    const double speed = e.terminal_nodes > 0 ? 1.0 - e.mean_terminal_depth_ply / horizon : 0.0;
    switch (id) {
    case TerminationReferenceId::TerminationProbability:
        return facts.terminal_within.back();
    case TerminationReferenceId::RemainingPliesMin:
        return facts.min_terminal_depth ? 1.0 - static_cast<double>(*facts.min_terminal_depth) / (horizon + 1.0) : 0.0;
    case TerminationReferenceId::TerminalDensity:
        return density;
    case TerminationReferenceId::Endability: {
        const double forcing =
            e.legal_replies == 0 ? 0.0 : static_cast<double>(e.forcing_replies) / static_cast<double>(e.legal_replies);
        return (density + forcing + speed) / 3.0;
    }
    case TerminationReferenceId::BuzzerBeater:
        return density - (1.0 - speed);
    }
    throw std::invalid_argument("unknown termination reference id");
}

/* {"責務": "select_termination_reference: 値が最大の候補を選ぶ（仕様は宣言を参照）"} */
std::size_t select_termination_reference(TerminationReferenceId id, std::span<const TerminationSearchResult> facts,
                                         std::uint32_t horizon_ply) {
    if (facts.empty())
        throw std::invalid_argument("termination reference candidates must not be empty");
    std::size_t chosen = 0;
    double best = termination_reference_value(id, facts[0], horizon_ply);
    for (std::size_t i = 1; i < facts.size(); ++i) {
        const double value = termination_reference_value(id, facts[i], horizon_ply);
        if (value > best) {
            best = value;
            chosen = i;
        }
    }
    return chosen;
}

/* {"責務": "register_termination_references: 5件を登録する（仕様は宣言を参照）"} */
std::size_t register_termination_references(kadoka::best::ParticipantRegistry& registry,
                                            const TerminationConfig& config, const TerminationSearchConfig& search) {
    validate_termination_config(config);
    std::size_t count = 0;
    for (const TerminationReferenceId id : kTerminationReferences) {
        kadoka::best::Participant participant;
        participant.kind = kadoka::best::ParticipantKind::classical;
        participant.family = "buzzer_beater";
        participant.layer = kadoka::best::LayerType::raw;
        participant.model_id = std::string(termination_reference_name(id));
        participant.model_version = "1";
        participant.search_config_hash =
            kadoka::best::compute_config_hash({{"horizon_ply", std::to_string(config.horizon_ply)},
                                               {"depth", std::to_string(search.depth)},
                                               {"node_budget", std::to_string(search.node_budget)}});
        participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"orchestrator", "none"}});
        participant.time_control_config_hash = kadoka::best::compute_config_hash({{"time_control", "none"}});
        const std::vector<std::string> problems = kadoka::best::validate_participant(participant);
        if (!problems.empty())
            throw std::invalid_argument("termination: invalid participant: " + problems.front());
        participant.id = kadoka::best::participant_id(participant);
        registry.register_participant(participant);
        ++count;
    }
    return count;
}

} /* namespace kadoka::specialty */
