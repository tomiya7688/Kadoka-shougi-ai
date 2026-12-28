#include "kadoka/kotodama_swamp/evaluation.hpp"

#include "kadoka/kotodama_swamp/replay_checker.hpp"
#include "kadoka/position.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::shogi::kotodama {

BundleMetrics evaluate_bundle(const std::string& name, const RuleBundle& bundle, const std::vector<std::string>& sfens,
                              std::uint64_t node_limit, std::uint64_t seed, bool check_fidelity,
                              ConflictPolicy conflict) {
    BundleMetrics metrics;
    metrics.name = name;
    for (const Rule& rule : bundle.rules) {
        metrics.rule_count += rule.state == RuleState::Active ? 1 : 0;
    }
    DecisionOptions options;
    options.seed = seed;
    options.extraction.node_limit = node_limit;
    options.conflict = conflict;
    for (const std::string& sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        const Position history[1] = {position};
        const DecisionTrace trace = decide(position, history, bundle, options);
        ++metrics.positions;
        metrics.selected.push_back(trace.selected);
        metrics.total_nodes += trace.nodes;
        metrics.full_trace_chars += trace_to_json(trace).size();
        metrics.explanation_chars += explain_short(trace).size();
        if (trace.selected.empty()) {
            ++metrics.no_move;
        } else if (std::any_of(trace.candidates.begin(), trace.candidates.end(),
                               [&](const CandidateRecord& c) { return c.usi == trace.selected; })) {
            ++metrics.legal_selected;
        }
        for (const CandidateRecord& candidate : trace.candidates) {
            if (candidate.verdict.empty() || candidate.reason.empty()) {
                ++metrics.trace_missing;
                break;
            }
        }
        if (!replay_trace(trace, true).ok) {
            ++metrics.replay_mismatch;
        }
        for (const ArgumentRecord& argument : trace.arguments) {
            if (argument.truth == Truth::Unknown && argument.label == "in") {
                ++metrics.unverified_assertions;
                break;
            }
        }
        const auto selected = std::find_if(trace.candidates.begin(), trace.candidates.end(),
                                           [&](const CandidateRecord& c) { return c.usi == trace.selected; });
        if (trace.stop_reason.rfind("fallback", 0) == 0 ||
            (selected != trace.candidates.end() && selected->verdict == "contested")) {
            ++metrics.unresolved;
        }
        if (check_fidelity && !check_explanation_fidelity(trace).ok) {
            ++metrics.fidelity_violations;
        }
    }
    return metrics;
}

std::vector<ComparisonVariant> make_comparison_variants(const RuleBundle& base,
                                                        const std::vector<RuleRecord>& learned) {
    const auto variant = [&](const std::string& name, ConflictPolicy conflict) {
        ComparisonVariant made{name, base, conflict};
        made.bundle.version = base.version + "." + name;
        return made;
    };
    const auto rule_of = [&](const std::string& id) -> const Rule& {
        const auto found =
            std::find_if(base.rules.begin(), base.rules.end(), [&](const Rule& r) { return r.id == id; });
        if (found == base.rules.end()) {
            throw std::invalid_argument("comparison needs rule: " + id);
        }
        return *found;
    };
    std::vector<ComparisonVariant> variants{variant("fixed", ConflictPolicy::Grounded)};
    ComparisonVariant composed = variant("composed", ConflictPolicy::Grounded);
    composed.bundle.rules.push_back(compose(rule_of("R040_safe_check"), rule_of("R030_safe_promotion"), "C001"));
    variants.push_back(std::move(composed));
    ComparisonVariant ilp = variant("ilp", ConflictPolicy::Grounded);
    for (const RuleRecord& record : learned) {
        if (record.adopted) {
            ilp.bundle.rules.push_back(record.rule);
        }
    }
    variants.push_back(std::move(ilp));
    ComparisonVariant no_exception = variant("no_exception", ConflictPolicy::Grounded);
    for (Rule& rule : no_exception.bundle.rules) {
        rule.exceptions.clear();
    }
    variants.push_back(std::move(no_exception));
    variants.push_back(variant("lexicographic", ConflictPolicy::LexicographicSides));
    for (const ComparisonVariant& made : variants) {
        (void)validate_bundle(made.bundle);
    }
    return variants;
}

std::vector<BundleMetrics> compare_variants(const std::vector<ComparisonVariant>& variants,
                                            const std::vector<std::string>& sfens, std::uint64_t node_limit,
                                            std::uint64_t seed, bool check_fidelity) {
    std::vector<BundleMetrics> results;
    for (const ComparisonVariant& variant : variants) {
        results.push_back(
            evaluate_bundle(variant.name, variant.bundle, sfens, node_limit, seed, check_fidelity, variant.conflict));
    }
    return results;
}

std::string comparison_to_text(const std::vector<BundleMetrics>& results) {
    std::string out = "name rules nodes unresolved replay_mismatch fidelity_violations chars differs\n";
    for (const BundleMetrics& m : results) {
        std::size_t differs = 0;
        const std::vector<std::string>& base = results.front().selected;
        for (std::size_t i = 0; i < m.selected.size() && i < base.size(); ++i) {
            differs += m.selected[i] != base[i] ? 1 : 0;
        }
        out += m.name;
        for (const std::uint64_t value :
             {std::uint64_t{m.rule_count}, m.total_nodes, std::uint64_t{m.unresolved}, std::uint64_t{m.replay_mismatch},
              std::uint64_t{m.fidelity_violations}, std::uint64_t{m.explanation_chars}, std::uint64_t{differs}}) {
            out += " " + std::to_string(value);
        }
        out += "\n";
    }
    return out;
}

PromotionDecision decide_promotion(const BundleMetrics& metrics, const HoldoutResult& holdout) {
    PromotionDecision decision;
    const auto require = [&](bool ok, const std::string& reason) {
        if (!ok) {
            decision.reasons.push_back(reason);
        }
    };
    require(metrics.positions > 0, "評価した局面が無い");
    require(metrics.legal_selected + metrics.no_move == metrics.positions, "合法でない着手がある");
    require(metrics.trace_missing == 0, "trace の欠落がある");
    require(metrics.replay_mismatch == 0, "独立 replay checker で再現できない着手がある(説明不能な着手は昇格不可)");
    require(metrics.unverified_assertions == 0, "未確認の論証を成立と断定している");
    require(metrics.fidelity_violations == 0, "説明の忠実性(反事実)に違反がある");
    require(holdout.independent, "独立 holdout の成績ではない");
    require(holdout.games >= holdout.min_games && holdout.games > 0, "holdout の対局数が足りない");
    require(holdout.score_delta_percent > 0.0, "独立 holdout で棋力が改善していない(規則数の増加は成功とみなさない)");
    decision.allowed = decision.reasons.empty();
    return decision;
}

} // namespace kadoka::shogi::kotodama
