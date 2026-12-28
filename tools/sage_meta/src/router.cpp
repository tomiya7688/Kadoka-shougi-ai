#include "kadoka/sage_meta/router.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>

namespace kadoka::sage_meta {

PositionDiagnosis diagnose(const shogi::Position& position) {
    PositionDiagnosis result;
    result.in_check = shogi::is_in_check(position, position.side_to_move());
    const auto moves = shogi::generate_legal_moves(position);
    result.legal_moves = moves.size();
    for (const auto& move : moves) {
        const auto next = position.after_move(move);
        if (shogi::is_in_check(next, next.side_to_move()))
            ++result.checking_moves;
    }
    return result;
}

std::string context_key(const PositionDiagnosis& diagnosis) {
    std::string key = diagnosis.in_check ? "check" : "quiet";
    key += diagnosis.checking_moves > 0 ? ".attack" : ".calm";
    // 区分の境界は仮の値（#443）
    key += diagnosis.candidate_gap < 0.05 ? ".close" : ".clear"; // 仮の値（#443）
    return key;
}

FixedRuleRouter::FixedRuleRouter(double gap_threshold) : gap_threshold_(gap_threshold) {}

std::string FixedRuleRouter::name() const {
    return "fixed_rule.v1";
}

std::vector<std::string> FixedRuleRouter::route(const PositionDiagnosis& diagnosis,
                                                const std::vector<ExpertCost>& available) const {
    std::vector<std::string> chosen;
    for (const auto& expert : available) {
        if (diagnosis.remaining_ms >= 0 && expert.cost_ms > static_cast<double>(diagnosis.remaining_ms))
            continue;
        const bool wanted =
            expert.id == "mate_solver" ? diagnosis.checking_moves > 0 : diagnosis.candidate_gap < gap_threshold_;
        if (wanted)
            chosen.push_back(expert.id);
    }
    return chosen;
}

ContextualRouter::ContextualRouter(const std::vector<Counterfactual>& samples, double budget_ms)
    : budget_ms_(budget_ms) {
    std::map<std::string, std::set<std::string>> experts;
    std::map<std::string, std::map<std::string, std::map<std::string, double>>> table;
    for (const auto& sample : samples) {
        experts[sample.context].insert(sample.expert_id);
        table[sample.context][sample.position_id][sample.expert_id] = sample.gain;
    }
    for (const auto& [context, positions] : table) {
        std::map<std::string, double> sums;
        std::size_t complete = 0;
        for (const auto& [position, gains] : positions) {
            if (gains.size() != experts[context].size())
                continue;
            ++complete;
            for (const auto& [id, gain] : gains)
                sums[id] += gain;
        }
        if (complete == 0)
            continue;
        for (auto& [id, sum] : sums)
            sum /= static_cast<double>(complete);
        gains_[context] = std::move(sums);
    }
}

std::string ContextualRouter::name() const {
    return budget_ms_ > 0 ? "cost_constrained.v1" : "contextual.v1";
}

std::vector<std::string> ContextualRouter::route(const PositionDiagnosis& diagnosis,
                                                 const std::vector<ExpertCost>& available) const {
    const auto found = gains_.find(context_key(diagnosis));
    if (found == gains_.end())
        return fallback_.route(diagnosis, available);
    std::vector<std::pair<double, ExpertCost>> ranked;
    for (const auto& expert : available) {
        const auto gain = found->second.find(expert.id);
        if (gain == found->second.end() || gain->second <= 0.0)
            continue;
        const double priority = budget_ms_ > 0 ? gain->second / std::max(expert.cost_ms, 1e-9) : gain->second;
        ranked.emplace_back(priority, expert);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    double limit = budget_ms_ > 0 ? budget_ms_ : -1.0;
    if (diagnosis.remaining_ms >= 0)
        limit = limit < 0 ? static_cast<double>(diagnosis.remaining_ms)
                          : std::min(limit, static_cast<double>(diagnosis.remaining_ms));
    std::vector<std::string> chosen;
    double spent = 0.0;
    for (const auto& [priority, expert] : ranked) {
        if (limit >= 0 && spent + expert.cost_ms > limit)
            continue;
        spent += expert.cost_ms;
        chosen.push_back(expert.id);
    }
    return chosen;
}

double router_regret(const Router& router, const std::vector<Counterfactual>& holdout,
                     const std::map<std::string, PositionDiagnosis>& diagnoses) {
    std::map<std::string, std::vector<Counterfactual>> positions;
    for (const auto& sample : holdout)
        positions[sample.position_id].push_back(sample);
    double total = 0.0;
    std::size_t count = 0;
    for (const auto& [id, samples] : positions) {
        const auto diagnosis = diagnoses.find(id);
        if (diagnosis == diagnoses.end())
            continue;
        std::vector<ExpertCost> available;
        for (const auto& sample : samples)
            available.push_back({sample.expert_id, sample.cost_ms});
        const auto chosen = router.route(diagnosis->second, available);
        double best = 0.0;
        double got = 0.0;
        for (const auto& sample : samples) {
            best = std::max(best, sample.gain);
            if (std::find(chosen.begin(), chosen.end(), sample.expert_id) != chosen.end())
                got = std::max(got, sample.gain);
        }
        total += best - got;
        ++count;
    }
    return count == 0 ? 0.0 : total / static_cast<double>(count);
}

std::vector<Ablation> ablate(const std::set<std::string>& parts,
                             const std::function<double(const std::set<std::string>&)>& evaluate) {
    const double full = evaluate(parts);
    std::vector<Ablation> result;
    for (const auto& part : parts) {
        auto without = parts;
        without.erase(part);
        const double contribution = full - evaluate(without);
        result.push_back({part, contribution, contribution > 0.0});
    }
    return result;
}

} // namespace kadoka::sage_meta
