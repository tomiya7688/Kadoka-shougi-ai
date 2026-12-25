#include "kadoka/game_discovery/discovery_telemetry.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::game_discovery {

std::string_view to_string(ComputeCategory category) noexcept {
    switch (category) {
    case ComputeCategory::RuleDiscovery:
        return "rule_discovery";
    case ComputeCategory::ActionProposal:
        return "action_proposal";
    case ComputeCategory::LegalityInference:
        return "legality_inference";
    case ComputeCategory::TransitionInference:
        return "transition_inference";
    case ComputeCategory::StrategyEvaluation:
        return "strategy_evaluation";
    case ComputeCategory::Search:
        return "search";
    case ComputeCategory::LearningUpdate:
        return "learning_update";
    }
    return "rule_discovery";
}

void DiscoveryCostLedger::add_interaction(std::uint64_t count) noexcept {
    interactions_ += count;
}

void DiscoveryCostLedger::add_compute(ComputeCategory category, double units) {
    if (!std::isfinite(units) || units < 0.0)
        throw std::invalid_argument("計算量は有限かつ0以上である必要があります");
    compute_units_[static_cast<std::size_t>(category)] += units;
}

bool DiscoveryCostLedger::mark_milestone(const std::string& name) {
    // 同じ名前の節目は初到達の記録だけを残す。
    for (const DiscoveryMilestone& milestone : milestones_) {
        if (milestone.name == name)
            return false;
    }
    milestones_.push_back(DiscoveryMilestone{name, interactions_, total_compute()});
    return true;
}

std::uint64_t DiscoveryCostLedger::interactions() const noexcept {
    return interactions_;
}

double DiscoveryCostLedger::compute_units(ComputeCategory category) const noexcept {
    return compute_units_[static_cast<std::size_t>(category)];
}

double DiscoveryCostLedger::total_compute() const noexcept {
    double total = 0.0;
    for (const double units : compute_units_)
        total += units;
    return total;
}

double DiscoveryCostLedger::rule_discovery_share() const noexcept {
    const double total = total_compute();
    if (total <= 0.0)
        return 0.0;
    return compute_units(ComputeCategory::RuleDiscovery) / total;
}

const std::vector<DiscoveryMilestone>& DiscoveryCostLedger::milestones() const noexcept {
    return milestones_;
}

std::string_view to_string(DiscoveryFailure failure) noexcept {
    switch (failure) {
    case DiscoveryFailure::RuleHallucination:
        return "RULE_HALLUCINATION";
    case DiscoveryFailure::IllegalConfidence:
        return "ILLEGAL_CONFIDENCE";
    case DiscoveryFailure::RuleUnderexploration:
        return "RULE_UNDEREXPLORATION";
    case DiscoveryFailure::RuleOverexploration:
        return "RULE_OVEREXPLORATION";
    case DiscoveryFailure::StrategyBeforeRules:
        return "STRATEGY_BEFORE_RULES";
    case DiscoveryFailure::RulesWithoutStrategy:
        return "RULES_WITHOUT_STRATEGY";
    case DiscoveryFailure::CatastrophicRulePersistence:
        return "CATASTROPHIC_RULE_PERSISTENCE";
    case DiscoveryFailure::SpuriousRule:
        return "SPURIOUS_RULE";
    case DiscoveryFailure::RewardMisidentification:
        return "REWARD_MISIDENTIFICATION";
    case DiscoveryFailure::TerminalRuleFailure:
        return "TERMINAL_RULE_FAILURE";
    case DiscoveryFailure::ActionSpaceCollapse:
        return "ACTION_SPACE_COLLAPSE";
    case DiscoveryFailure::ComputeDrownedByDiscovery:
        return "COMPUTE_DROWNED_BY_DISCOVERY";
    case DiscoveryFailure::TransferNegative:
        return "TRANSFER_NEGATIVE";
    case DiscoveryFailure::VariantAdaptationFailure:
        return "VARIANT_ADAPTATION_FAILURE";
    }
    return "RULE_HALLUCINATION";
}

const std::array<DiscoveryFailure, 14>& all_discovery_failures() noexcept {
    static const std::array<DiscoveryFailure, 14> failures = {
        DiscoveryFailure::RuleHallucination,
        DiscoveryFailure::IllegalConfidence,
        DiscoveryFailure::RuleUnderexploration,
        DiscoveryFailure::RuleOverexploration,
        DiscoveryFailure::StrategyBeforeRules,
        DiscoveryFailure::RulesWithoutStrategy,
        DiscoveryFailure::CatastrophicRulePersistence,
        DiscoveryFailure::SpuriousRule,
        DiscoveryFailure::RewardMisidentification,
        DiscoveryFailure::TerminalRuleFailure,
        DiscoveryFailure::ActionSpaceCollapse,
        DiscoveryFailure::ComputeDrownedByDiscovery,
        DiscoveryFailure::TransferNegative,
        DiscoveryFailure::VariantAdaptationFailure,
    };
    return failures;
}

} // namespace kadoka::game_discovery
