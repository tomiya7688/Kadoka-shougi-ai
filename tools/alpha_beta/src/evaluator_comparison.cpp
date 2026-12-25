#include "kadoka/alpha_beta/evaluator_comparison.hpp"

#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::alpha_beta {

ComparisonBudget::ComparisonBudget(BudgetMetric metric, double limit) : metric_(metric), limit_(limit) {
    if (!std::isfinite(limit_) || limit_ <= 0.0)
        throw std::invalid_argument("budget limit must be a positive finite number");
}

bool ComparisonBudget::within(const ComparisonRecord& record) const noexcept {
    if (metric_ == BudgetMetric::Nodes)
        return static_cast<double>(record.nodes) <= limit_;
    return record.cpu_seconds <= limit_;
}

std::vector<EvaluatorSummary> summarize_by_budget(const std::vector<ComparisonRecord>& records,
                                                  const ComparisonBudget& budget) {
    /* 評価器の名前で並べるため、名前をキーにした表に数える。 */
    std::map<std::string, EvaluatorSummary> table;
    for (const ComparisonRecord& record : records) {
        if (record.evaluator.empty())
            throw std::invalid_argument("evaluator name must not be empty");
        if (!std::isfinite(record.cpu_seconds) || record.cpu_seconds < 0.0)
            throw std::invalid_argument("cpu seconds must be a non-negative finite number");

        auto found = table.find(record.evaluator);
        if (found == table.end()) {
            EvaluatorSummary fresh{record.evaluator, 0, 0, 0, 0, 0, std::nullopt};
            found = table.emplace(record.evaluator, std::move(fresh)).first;
        }
        EvaluatorSummary& summary = found->second;
        if (!budget.within(record)) {
            ++summary.over_budget;
            continue;
        }
        ++summary.games;
        switch (record.outcome) {
        case ComparisonOutcome::Win:
            ++summary.wins;
            break;
        case ComparisonOutcome::Draw:
            ++summary.draws;
            break;
        case ComparisonOutcome::Loss:
            ++summary.losses;
            break;
        }
    }

    std::vector<EvaluatorSummary> result;
    result.reserve(table.size());
    for (auto& entry : table) {
        EvaluatorSummary& summary = entry.second;
        if (summary.games > 0) {
            const double points = static_cast<double>(summary.wins) + 0.5 * static_cast<double>(summary.draws);
            summary.score_rate = points / static_cast<double>(summary.games);
        }
        result.push_back(std::move(summary));
    }
    return result;
}

} /* namespace kadoka::alpha_beta */
