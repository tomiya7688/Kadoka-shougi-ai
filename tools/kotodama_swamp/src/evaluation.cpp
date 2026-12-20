#include "kadoka/kotodama_swamp/evaluation.hpp"

#include "kadoka/kotodama_swamp/replay_checker.hpp"
#include "kadoka/position.hpp"

#include <algorithm>

namespace kadoka::shogi::kotodama {

BundleMetrics evaluate_bundle(const std::string& name, const RuleBundle& bundle, const std::vector<std::string>& sfens,
                              std::uint64_t node_limit, std::uint64_t seed, bool check_fidelity) {
    BundleMetrics metrics;
    metrics.name = name;
    for (const Rule& rule : bundle.rules) {
        metrics.rule_count += rule.state == RuleState::Active ? 1 : 0;
    }
    DecisionOptions options;
    options.seed = seed;
    options.extraction.node_limit = node_limit;
    for (const std::string& sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        const Position history[1] = {position};
        const DecisionTrace trace = decide(position, history, bundle, options);
        ++metrics.positions;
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
