#include "kadoka/game_discovery/discovery_benchmark.hpp"

#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::game_discovery {

LegalityScore legality_score(const std::vector<DiscoveryRecord>& records) {
    std::uint64_t true_positive = 0;
    std::uint64_t predicted = 0;
    std::uint64_t actual = 0;
    for (const DiscoveryRecord& record : records) {
        if (!record.predicted_legal || !record.actual_legal)
            continue;
        predicted += *record.predicted_legal ? 1 : 0;
        actual += *record.actual_legal ? 1 : 0;
        true_positive += *record.predicted_legal && *record.actual_legal ? 1 : 0;
    }
    LegalityScore score;
    if (predicted != 0)
        score.precision = static_cast<double>(true_positive) / static_cast<double>(predicted);
    if (actual != 0)
        score.recall = static_cast<double>(true_positive) / static_cast<double>(actual);
    return score;
}

BenchmarkRow make_benchmark_row(std::string agent_id, std::string game_id, RuleKnowledgeLevel level,
                                LearnerOrigin origin, const EpisodeResult& result, const DiscoveryCostLedger& ledger) {
    if (agent_id.empty() || game_id.empty())
        throw std::invalid_argument("agent_id と game_id が必要です");
    BenchmarkRow row;
    row.agent_id = std::move(agent_id);
    row.game_id = std::move(game_id);
    row.level = level;
    row.origin = origin;
    row.interactions = result.interactions;
    row.illegal_attempts = result.illegal_attempts;
    row.total_reward = result.total_reward;
    row.legality = legality_score(result.records);
    row.total_compute = ledger.total_compute();
    row.rule_discovery_share = ledger.rule_discovery_share();
    for (const DiscoveryMilestone& milestone : ledger.milestones()) {
        if (milestone.name == "first_legal_action")
            row.first_legal_interactions = milestone.interactions;
        else if (milestone.name == "first_win")
            row.first_win_interactions = milestone.interactions;
    }
    return row;
}

std::vector<std::string> missing_full_rules_controls(const std::vector<BenchmarkRow>& rows) {
    std::set<std::pair<std::string, std::string>> controlled;
    for (const BenchmarkRow& row : rows) {
        if (row.level == RuleKnowledgeLevel::R0)
            controlled.insert({row.agent_id, row.game_id});
    }
    std::set<std::string> missing;
    for (const BenchmarkRow& row : rows) {
        if (controlled.count({row.agent_id, row.game_id}) == 0)
            missing.insert(row.agent_id + "/" + row.game_id);
    }
    return {missing.begin(), missing.end()};
}

} // namespace kadoka::game_discovery
