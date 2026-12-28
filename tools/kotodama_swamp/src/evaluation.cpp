#include "kadoka/kotodama_swamp/evaluation.hpp"

#include "kadoka/kotodama_swamp/replay_checker.hpp"
#include "kadoka/position.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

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

MatchSummary play_bundle_match(const RuleBundle& challenger, const RuleBundle& champion,
                               const std::vector<std::string>& openings, std::size_t max_plies,
                               std::uint64_t node_limit, std::uint64_t seed) {
    MatchSummary summary;
    DecisionOptions options;
    options.seed = seed;
    options.extraction.node_limit = node_limit;
    for (const std::string& opening : openings) {
        for (const Color side : {Color::Black, Color::White}) {
            std::vector<Position> history{Position::from_sfen(opening)};
            std::optional<Color> winner;
            bool finished = false;
            for (std::size_t ply = 0; ply < max_plies && !finished; ++ply) {
                const Position position = history.back();
                const RuleBundle& bundle = position.side_to_move() == side ? challenger : champion;
                const DecisionTrace trace = decide(position, history, bundle, options);
                if (trace.selected.empty()) {
                    winner = opposite(position.side_to_move());
                    finished = true;
                    break;
                }
                history.push_back(position.after_move(*move_from_usi(position, trace.selected)));
                const TerminalPositionResult terminal = adjudicate_terminal_position(history.back());
                const RepetitionStatus repetition = adjudicate_repetition(history).status;
                if (terminal.winner) {
                    winner = terminal.winner;
                    finished = true;
                } else if (repetition != RepetitionStatus::None) {
                    if (repetition == RepetitionStatus::BlackLosesPerpetualCheck) {
                        winner = Color::White;
                    } else if (repetition == RepetitionStatus::WhiteLosesPerpetualCheck) {
                        winner = Color::Black;
                    }
                    finished = true;
                }
            }
            ++summary.games;
            if (!finished) {
                ++summary.unfinished;
            } else if (!winner) {
                ++summary.draws;
            } else {
                ++(*winner == side ? summary.wins : summary.losses);
            }
        }
    }
    if (summary.games != 0) {
        const double games = static_cast<double>(summary.games);
        const double score =
            (static_cast<double>(summary.wins) + 0.5 * static_cast<double>(summary.draws + summary.unfinished)) / games;
        const double bounded = std::clamp(score, 0.5 / games, 1.0 - 0.5 / games);
        summary.score_percent = 100.0 * score;
        summary.elo_difference = -400.0 * std::log10(1.0 / bounded - 1.0);
    }
    return summary;
}

HoldoutResult holdout_from_match(const MatchSummary& match, bool independent, std::size_t min_games) {
    return HoldoutResult{independent, match.games, match.games == 0 ? 0.0 : match.score_percent - 50.0, min_games};
}

std::string priority_only_choice(const DecisionTrace& trace) {
    std::string best;
    std::pair<bool, std::vector<int>> best_key;
    std::uint64_t best_hash = 0;
    for (const CandidateRecord& candidate : trace.candidates) {
        std::vector<int> supports;
        int oppose = -1;
        bool opposed = false;
        for (const ArgumentRecord& argument : trace.arguments) {
            if (argument.move != candidate.usi || argument.truth == Truth::Unknown) {
                continue;
            }
            if (argument.support) {
                supports.push_back(argument.priority);
            } else {
                oppose = opposed ? std::max(oppose, argument.priority) : argument.priority;
                opposed = true;
            }
        }
        std::sort(supports.begin(), supports.end(), std::greater<int>());
        const bool survives = !opposed || (!supports.empty() && supports.front() > oppose);
        const std::pair<bool, std::vector<int>> key{survives, std::move(supports)};
        const std::uint64_t hash = tiebreak_hash(trace.seed, candidate.usi);
        if (best.empty() || key > best_key || (key == best_key && hash < best_hash)) {
            best = candidate.usi;
            best_key = key;
            best_hash = hash;
        }
    }
    return best;
}

ResolutionComparison compare_resolution(const RuleBundle& bundle, const std::vector<std::string>& sfens,
                                        std::uint64_t node_limit, std::uint64_t seed) {
    ResolutionComparison comparison;
    DecisionOptions options;
    options.seed = seed;
    options.extraction.node_limit = node_limit;
    for (const std::string& sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        const Position history[1] = {position};
        const DecisionTrace trace = decide(position, history, bundle, options);
        ++comparison.positions;
        comparison.agreed += priority_only_choice(trace) == trace.selected ? 1 : 0;
    }
    return comparison;
}

} // namespace kadoka::shogi::kotodama
