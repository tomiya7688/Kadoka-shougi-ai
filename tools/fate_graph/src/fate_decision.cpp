#include "kadoka/fate/fate_decision.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace kadoka::fate {
namespace {

// { "責務": { "variant_input": "変種に応じた得点用のグラフと候補を作る。通常の選択関数に渡せる形にする" } }
std::pair<FateGraph, std::vector<CandidateMove>> variant_input(const FateAnalysis& analysis, FateVariant variant) {
    FateGraph graph = analysis.graph;
    std::vector<CandidateMove> candidates = analysis.candidates;
    if (variant == FateVariant::Default || variant == FateVariant::FateBreakObjective) {
        return {graph, candidates};
    }
    if (variant == FateVariant::FutureEventDetector) {
        // 前提を使わず、未来ごとに1ノードを置いて消えた未来の危険を足す
        graph = {};
        for (std::size_t g = 0; g < analysis.goals.size(); ++g) {
            const auto id = static_cast<FateNodeId>(g * 2);
            graph.nodes.push_back({id, FateNodeType::SquareControl, 1.0, analysis.goals[g].event.damage, 1.0, 1.0});
            graph.nodes.push_back({id + 1, FateNodeType::SquareControl, 0.0, 0.0, 0.0, 1.0});
            graph.edges.push_back({id, id + 1, 1.0, FateEdgeStatus::Unproven});
            graph.goals.push_back({static_cast<std::uint32_t>(g), analysis.goals[g].event.type, id + 1});
        }
        for (std::size_t m = 0; m < candidates.size(); ++m) {
            candidates[m].after.clear();
            for (std::size_t g = 0; g < analysis.goals.size(); ++g) {
                if (!analysis.alive[m][g]) {
                    candidates[m].after.push_back({static_cast<FateNodeId>(g * 2), 0.0, 1.0, 1.0});
                }
            }
        }
        return {graph, candidates};
    }
    const auto values = evaluate_criticality(analysis.graph);
    const auto top = std::max_element(values.begin(), values.end(),
                                      [](const auto& a, const auto& b) { return a.criticality < b.criticality; });
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        FateNode& node = graph.nodes[i];
        if (variant == FateVariant::CriticalPrerequisite && values[i].node != top->node) {
            node.damage = 0.0;
        } else if (variant == FateVariant::SharedDependencyBreaker && values[i].shared_dependency < 2) {
            node.damage = 0.0;
        } else if (variant == FateVariant::FateGraphOnly || variant == FateVariant::PrerequisiteExtractor) {
            node.confidence = 1.0;
            node.destroy_cost = 1.0;
            const bool extractor = variant == FateVariant::PrerequisiteExtractor;
            node.damage = extractor && values[i].shared_dependency > 0
                              ? 1.0 / static_cast<double>(values[i].shared_dependency)
                              : 1.0;
        }
    }
    if (variant == FateVariant::FateGraphOnly || variant == FateVariant::PrerequisiteExtractor) {
        for (auto& candidate : candidates) {
            for (auto& after : candidate.after) {
                after.confidence = 1.0;
                after.destroy_cost = 1.0;
            }
        }
    }
    return {graph, candidates};
}

// { "責務": { "trace_of": "解析と選択の結果を決定的な JSON にする" } }
std::string trace_of(const FateAnalysis& analysis, const FateSelection& selection, FateVariant variant) {
    std::ostringstream out;
    out << "{\"variant\":\"" << variant_name(variant) << "\",\"detector_version\":" << kEventDetectorVersion
        << ",\"extractor_version\":" << kExtractorVersion << ",\"futures\":[";
    for (std::size_t g = 0; g < analysis.goals.size(); ++g) {
        const auto& event = analysis.goals[g].event;
        out << (g ? "," : "") << "{\"type\":\"" << to_string(event.type) << "\",\"file\":" << int{event.square.file}
            << ",\"rank\":" << int{event.square.rank} << ",\"damage\":" << event.damage
            << ",\"routes\":" << analysis.goals[g].routes.size() << "}";
    }
    out << "],\"prerequisites\":[";
    bool first = true;
    for (const auto& value : evaluate_criticality(analysis.graph)) {
        if (value.shared_dependency == 0) {
            continue;
        }
        const auto& key = analysis.keys[value.node];
        out << (first ? "" : ",") << "{\"id\":" << value.node << ",\"type\":\"" << to_string(key.type)
            << "\",\"file\":" << int{key.square.file} << ",\"rank\":" << int{key.square.rank}
            << ",\"criticality\":" << value.criticality << ",\"destroy_cost\":" << value.destroy_cost
            << ",\"shared\":" << value.shared_dependency << "}";
        first = false;
    }
    out << "],\"candidates\":[";
    for (std::size_t i = 0; i < selection.evaluated.size(); ++i) {
        const auto& score = selection.evaluated[i];
        out << (i ? "," : "") << "{\"move_index\":" << score.move_index << ",\"base\":" << score.base_score
            << ",\"fate_break\":" << score.fate_break_score
            << ",\"in_floor\":" << (score.within_floor ? "true" : "false") << "}";
    }
    out << "]}";
    return out.str();
}

} // namespace

std::string_view variant_name(FateVariant variant) {
    switch (variant) {
    case FateVariant::Default:
        return "fate_guide_v1";
    case FateVariant::FutureEventDetector:
        return "pure_future_event_detector_v1";
    case FateVariant::PrerequisiteExtractor:
        return "pure_prerequisite_extractor_v1";
    case FateVariant::FateGraphOnly:
        return "pure_fate_graph_v1";
    case FateVariant::CriticalPrerequisite:
        return "pure_critical_prerequisite_v1";
    case FateVariant::FateBreakObjective:
        return "pure_fate_break_objective_v1";
    case FateVariant::SharedDependencyBreaker:
        return "pure_shared_dependency_breaker_v1";
    }
    throw std::invalid_argument("未知の変種");
}

const FateAnalysis& FateTurnContext::get(const shogi::Position& position, const FateAnalysisConfig& config,
                                         const std::function<bool()>& cancelled) {
    std::ostringstream key;
    key << position.to_sfen() << '|' << config.top_k << ',' << config.max_fate_nodes << ',' << config.max_routes << ','
        << config.top_n << ',' << config.base_depth << ',' << config.base_node_limit << '|' << kEventDetectorVersion
        << ',' << kExtractorVersion;
    if (key.str() == key_) {
        return analysis_;
    }
    key_.clear();
    const auto lines = collect_threat_lines(position, cancelled, config.max_routes);
    analysis_ = analyze_fate(position, lines, config, cancelled);
    // 筋の収集中の取消は空の筋になるため、ここでも確かめる
    analysis_.cancelled = analysis_.cancelled || (cancelled && cancelled());
    if (!analysis_.cancelled) {
        key_ = key.str();
        ++builds_;
    }
    return analysis_;
}

FateDecision decide_fate_move(const shogi::Position& position, const FateDecisionConfig& config,
                              FateTurnContext& context, const std::function<bool()>& cancelled) {
    FateDecision decision;
    FateAnalysisConfig budget = config.analysis;
    budget.top_n = config.selection.top_n;
    const FateAnalysis& analysis = context.get(position, budget, cancelled);
    if (analysis.cancelled) {
        decision.stop = FateDecisionStop::Cancelled;
        return decision;
    }
    if (analysis.moves.empty()) {
        return decision;
    }
    const auto [graph, candidates] = variant_input(analysis, config.variant);
    FateSelectionConfig selection = config.selection;
    // 検出器だけの変種はグラフを作り直すため、ノード数は実際の数まで許す
    selection.max_fate_nodes = std::max(config.analysis.max_fate_nodes, graph.nodes.size());
    selection.apply_strength_floor = config.variant == FateVariant::Default && selection.apply_strength_floor;
    const auto result = select_fate_break_move(graph, candidates, selection);
    decision.stop = analysis.goals.empty() ? FateDecisionStop::NoThreat : FateDecisionStop::Selected;
    // 未来が無ければ全候補が0点で、基礎評価の最善手が残る
    decision.move = analysis.moves.at(*result.move_index);
    decision.trace_json = trace_of(analysis, result, config.variant);
    return decision;
}

specialty::ObjectiveResult FateBreakObjective::evaluate(const specialty::CandidateContext& candidate,
                                                        const specialty::EpisodeState& /*episode*/) const {
    if (candidate.before == nullptr) {
        throw std::invalid_argument("before が必要");
    }
    const FateAnalysis& analysis = context_.get(*candidate.before, config_);
    const auto found = std::find_if(analysis.moves.begin(), analysis.moves.end(), [&](const shogi::Move& m) {
        return m.from == candidate.move.from && m.to == candidate.move.to &&
               m.drop_piece == candidate.move.drop_piece && m.promote == candidate.move.promote;
    });
    if (found == analysis.moves.end()) {
        throw std::invalid_argument("指し手が合法手でない");
    }
    const auto before = evaluate_criticality(analysis.graph);
    double total = 0.0;
    double confidence = 0.0;
    std::size_t count = 0;
    for (const auto& value : before) {
        total += value.criticality;
        if (value.shared_dependency > 0) {
            confidence += value.confidence;
            ++count;
        }
    }
    const double raw =
        fate_break_score(before, analysis.candidates[static_cast<std::size_t>(found - analysis.moves.begin())]);
    specialty::ObjectiveResult result;
    result.score = total > 0.0 ? std::clamp(raw / total, -1.0, 1.0) : 0.0;
    result.confidence = count > 0 ? confidence / static_cast<double>(count) : 0.0;
    result.metrics = {{"fate_break_score", raw}, {"futures", static_cast<double>(analysis.goals.size())}};
    specialty::validate_objective_result(result);
    return result;
}

std::vector<FateCausalRecord> reanalyze_position(const shogi::Position& position, const ThreatLine& actual_line,
                                                 double outcome, const FateAnalysisConfig& config) {
    FateAnalysisConfig all_moves = config;
    all_moves.top_n = 0; // 介入は全合法手で行う
    const FateAnalysis analysis = analyze_fate(position, {actual_line}, all_moves);
    std::vector<FateCausalRecord> records;
    for (std::size_t g = 0; g < analysis.goals.size(); ++g) {
        const FateNodeId root = analysis.graph.goals[g].root;
        for (const auto& edge : analysis.graph.edges) {
            if (edge.consequence != root) {
                continue;
            }
            std::size_t destroyed = 0;
            for (std::size_t m = 0; m < analysis.candidates.size(); ++m) {
                const auto& after = analysis.candidates[m].after;
                if (!analysis.alive[m][g] && std::any_of(after.begin(), after.end(),
                                                         [&](const auto& a) { return a.node == edge.prerequisite; })) {
                    ++destroyed;
                }
            }
            const double share = analysis.moves.empty()
                                     ? 0.0
                                     : static_cast<double>(destroyed) / static_cast<double>(analysis.moves.size());
            records.push_back({position.to_sfen(), analysis.goals[g].event.type, analysis.keys[edge.prerequisite],
                               edge.dependency_strength, share, outcome});
        }
    }
    return records;
}

} // namespace kadoka::fate
