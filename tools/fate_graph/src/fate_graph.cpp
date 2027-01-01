#include "kadoka/fate/fate_graph.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kadoka::fate {
namespace {

// 臨界度の分母に足す下限（#387 既存の比率の許容誤差 kRatioTolerance と同じ桁）
constexpr double kDestroyCostEpsilon = 1e-9; // #387

// 不正な入力を std::invalid_argument で通知する
[[noreturn]] void fail(const std::string& message) {
    throw std::invalid_argument(message);
}

// 値が0以上1以下の有限値であることを確かめる
void require_unit_interval(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        fail(std::string(name) + " は0以上1以下の有限値であること");
    }
}

// 値が0以上の有限値であることを確かめる
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        fail(std::string(name) + " は0以上の有限値であること");
    }
}

// 前提ノードの識別子から配列の位置を引く表を作る。識別子の重複は不正
std::unordered_map<FateNodeId, std::size_t> build_index(const FateGraph& graph) {
    std::unordered_map<FateNodeId, std::size_t> index;
    index.reserve(graph.nodes.size());
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        if (!index.emplace(graph.nodes[i].id, i).second) {
            fail("前提ノードの識別子が重複している");
        }
    }
    return index;
}

// 辺を前提から結果へ向けて、結果ごとの前提の一覧を作る。依存の強さが0の辺は含めない。
// 有効な Or の辺が2本以上ある結果の Or の辺は代替の組なので、前提の一覧に入れない
std::vector<std::vector<std::size_t>> build_prerequisites(const FateGraph& graph,
                                                          const std::unordered_map<FateNodeId, std::size_t>& index) {
    std::vector<std::size_t> active_or(graph.nodes.size(), 0);
    for (const auto& edge : graph.edges) {
        if (edge.dependency_strength > 0.0 && edge.join == FateJoin::Or) {
            ++active_or[index.at(edge.consequence)];
        }
    }
    std::vector<std::vector<std::size_t>> prerequisites(graph.nodes.size());
    for (const auto& edge : graph.edges) {
        if (edge.dependency_strength <= 0.0) {
            continue;
        }
        const std::size_t consequence = index.at(edge.consequence);
        if (edge.join == FateJoin::Or && active_or[consequence] >= 2) {
            continue;
        }
        prerequisites[consequence].push_back(index.at(edge.prerequisite));
    }
    return prerequisites;
}

// グラフの値・参照・非巡回性を検査する（予算は見ない）
void validate_structure(const FateGraph& graph) {
    const auto index = build_index(graph);
    for (const auto& node : graph.nodes) {
        require_unit_interval(node.necessity, "necessity");
        require_unit_interval(node.confidence, "confidence");
        require_non_negative(node.damage, "damage");
        require_non_negative(node.destroy_cost, "destroy_cost");
    }
    for (const auto& edge : graph.edges) {
        if (!index.contains(edge.prerequisite) || !index.contains(edge.consequence)) {
            fail("辺の参照先が前提ノードに無い");
        }
        if (edge.prerequisite == edge.consequence) {
            fail("辺が自分自身を参照している");
        }
        require_unit_interval(edge.dependency_strength, "dependency_strength");
        if (edge.join != FateJoin::And && edge.join != FateJoin::Or) {
            fail("辺の join は And か Or であること");
        }
    }

    std::unordered_set<std::uint32_t> goal_ids;
    for (const auto& goal : graph.goals) {
        if (!goal_ids.insert(goal.goal_id).second) {
            fail("未来の識別子が重複している");
        }
        if (!index.contains(goal.root)) {
            fail("未来の根ノードが前提ノードに無い");
        }
    }

    // Kahn の方法で巡回を検出する。全ノードを取り出せなければ巡回がある
    const std::size_t n = graph.nodes.size();
    std::vector<std::vector<std::size_t>> successors(n);
    std::vector<std::size_t> indegree(n, 0);
    for (const auto& edge : graph.edges) {
        const std::size_t from = index.at(edge.prerequisite);
        const std::size_t to = index.at(edge.consequence);
        successors[from].push_back(to);
        ++indegree[to];
    }
    std::vector<std::size_t> ready;
    for (std::size_t i = 0; i < n; ++i) {
        if (indegree[i] == 0) {
            ready.push_back(i);
        }
    }
    std::size_t removed = 0;
    while (!ready.empty()) {
        const std::size_t current = ready.back();
        ready.pop_back();
        ++removed;
        for (const std::size_t next : successors[current]) {
            if (--indegree[next] == 0) {
                ready.push_back(next);
            }
        }
    }
    if (removed != n) {
        fail("前提グラフに巡回がある（DAG であること）");
    }
}

// 候補手の値（基礎評価・変わる前提の値）が範囲内で、前提ノードが重複しないかを確かめる
void validate_candidate(const CandidateMove& candidate) {
    if (!std::isfinite(candidate.base_score)) {
        fail("base_score は有限値であること");
    }
    std::unordered_set<FateNodeId> seen;
    for (const auto& after : candidate.after) {
        require_unit_interval(after.necessity, "after.necessity");
        require_unit_interval(after.confidence, "after.confidence");
        require_non_negative(after.destroy_cost, "after.destroy_cost");
        if (!seen.insert(after.node).second) {
            fail("候補手の前提ノードが重複している");
        }
    }
}

} // namespace

std::string_view to_string(FutureEventType type) {
    switch (type) {
    case FutureEventType::MateAttack:
        return "mate_attack";
    case FutureEventType::KingZoneInvasion:
        return "king_zone_invasion";
    case FutureEventType::MajorMaterialGain:
        return "major_material_gain";
    case FutureEventType::Promotion:
        return "promotion";
    case FutureEventType::LineOpening:
        return "line_opening";
    case FutureEventType::Breakthrough:
        return "breakthrough";
    case FutureEventType::ImportantSquareOccupation:
        return "important_square_occupation";
    case FutureEventType::EscapeSquareRemoval:
        return "escape_square_removal";
    }
    fail("未知の未来事象の種類");
}

std::string_view to_string(FateNodeType type) {
    switch (type) {
    case FateNodeType::SquareControl:
        return "square_control";
    case FateNodeType::PiecePresence:
        return "piece_presence";
    case FateNodeType::PieceAbsence:
        return "piece_absence";
    case FateNodeType::OpenLine:
        return "open_line";
    case FateNodeType::MaterialResource:
        return "material_resource";
    case FateNodeType::PromotionAccess:
        return "promotion_access";
    case FateNodeType::KingEscapeRemoved:
        return "king_escape_removed";
    }
    fail("未知の前提ノードの種類");
}

void validate_fate_graph(const FateGraph& graph, std::size_t max_fate_nodes) {
    if (graph.nodes.size() > max_fate_nodes) {
        fail("前提ノードの数が予算 max_fate_nodes を超えている");
    }
    validate_structure(graph);
}

std::vector<NodeCriticality> evaluate_criticality(const FateGraph& graph) {
    validate_structure(graph);
    const auto index = build_index(graph);
    const auto prerequisites = build_prerequisites(graph, index);
    const std::size_t n = graph.nodes.size();

    // 未証明の辺の数を結果ノードごとに数える（辺の状態は依存の数に影響しない）
    std::vector<std::size_t> unproven(n, 0);
    for (const auto& edge : graph.edges) {
        if (edge.status == FateEdgeStatus::Unproven) {
            ++unproven[index.at(edge.consequence)];
        }
    }

    // 未来ごとに前提をたどり、到達した前提を1回ずつ数える。未来ノード自身は数えない
    std::vector<std::size_t> shared(n, 0);
    for (const auto& goal : graph.goals) {
        const std::size_t root = index.at(goal.root);
        std::vector<bool> visited(n, false);
        visited[root] = true;
        std::vector<std::size_t> stack{root};
        while (!stack.empty()) {
            const std::size_t current = stack.back();
            stack.pop_back();
            for (const std::size_t prerequisite : prerequisites[current]) {
                if (!visited[prerequisite]) {
                    visited[prerequisite] = true;
                    ++shared[prerequisite];
                    stack.push_back(prerequisite);
                }
            }
        }
    }

    std::vector<NodeCriticality> result;
    result.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& node = graph.nodes[i];
        NodeCriticality entry;
        entry.node = node.id;
        entry.necessity = node.necessity;
        entry.damage = node.damage;
        entry.shared_dependency = shared[i];
        entry.confidence = node.confidence;
        entry.destroy_cost = node.destroy_cost;
        entry.criticality =
            criticality_value(node.necessity, node.damage, shared[i], node.confidence, node.destroy_cost);
        entry.unproven_incoming_edges = unproven[i];
        result.push_back(entry);
    }
    return result;
}

double criticality_value(double necessity, double damage, std::size_t shared_dependency, double confidence,
                         double destroy_cost) {
    return necessity * damage * static_cast<double>(shared_dependency) * confidence /
           (destroy_cost + kDestroyCostEpsilon);
}

double fate_break_score(const std::vector<NodeCriticality>& before, const CandidateMove& candidate) {
    validate_candidate(candidate);

    std::unordered_map<FateNodeId, std::size_t> position;
    position.reserve(before.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        position.emplace(before[i].node, i);
    }

    double total = 0.0;
    for (const auto& after : candidate.after) {
        const auto found = position.find(after.node);
        if (found == position.end()) {
            fail("候補手の前提ノードが before に無い");
        }
        const NodeCriticality& base = before[found->second];
        // 候補手の後も、共有依存と危険の大きさは変わらないものとして扱う
        const double after_value = criticality_value(after.necessity, base.damage, base.shared_dependency,
                                                     after.confidence, after.destroy_cost);
        total += base.criticality - after_value;
    }
    return total;
}

FateSelection select_fate_break_move(const FateGraph& graph, const std::vector<CandidateMove>& candidates,
                                     const FateSelectionConfig& config) {
    validate_fate_graph(graph, config.max_fate_nodes);
    if (config.top_n == 0) {
        fail("top_n は1以上であること");
    }
    require_non_negative(config.epsilon_cp, "epsilon_cp");

    std::unordered_set<std::uint32_t> move_ids;
    for (const auto& candidate : candidates) {
        validate_candidate(candidate);
        if (!move_ids.insert(candidate.move_index).second) {
            fail("候補手の move_index が重複している");
        }
    }

    FateSelection result;
    if (candidates.empty()) {
        result.stop_reason = FateStopReason::NoCandidates;
        return result;
    }

    // 基礎評価の高い順、同点は move_index の小さい順に並べ、上位 top_n 手に絞る
    std::vector<CandidateMove> ranked = candidates;
    std::sort(ranked.begin(), ranked.end(), [](const CandidateMove& left, const CandidateMove& right) {
        if (left.base_score != right.base_score) {
            return left.base_score > right.base_score;
        }
        return left.move_index < right.move_index;
    });
    if (ranked.size() > config.top_n) {
        ranked.resize(config.top_n);
    }

    const auto before = evaluate_criticality(graph);
    const double best_base = ranked.front().base_score;
    for (const auto& candidate : ranked) {
        FateCandidateScore score;
        score.move_index = candidate.move_index;
        score.base_score = candidate.base_score;
        score.fate_break_score = fate_break_score(before, candidate);
        // 強さの下限: 最良の基礎評価から epsilon_cp 以内の手だけを選択の対象にする
        score.within_floor = !config.apply_strength_floor || candidate.base_score >= best_base - config.epsilon_cp;
        result.evaluated.push_back(score);
    }

    // 並び順の先頭を優先し、より大きい得点だけで入れ替える。同点は基礎評価の高い手が残る
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < result.evaluated.size(); ++i) {
        if (!result.evaluated[i].within_floor) {
            continue;
        }
        if (!best.has_value() || result.evaluated[i].fate_break_score > result.evaluated[*best].fate_break_score) {
            best = i;
        }
    }
    // 最良の基礎評価の手は必ず下限を満たすため、best は空にならない
    result.stop_reason = FateStopReason::Selected;
    result.move_index = result.evaluated[*best].move_index;
    return result;
}

// 予算の値が1以上で、#387 の提案上限以下であることを確かめる
void require_budget_range(std::size_t value, std::size_t upper, const char* name) {
    if (value < 1 || value > upper) {
        fail(std::string(name) + " は1以上" + std::to_string(upper) + "以下であること");
    }
}

void validate_fate_budget(const FateBudget& budget) {
    require_budget_range(budget.top_n, 8, "top_n");                    // #387 提案上限 N <= 8
    require_budget_range(budget.top_k, 4, "top_k");                    // #387 提案上限 K <= 4
    require_budget_range(budget.max_fate_nodes, 32, "max_fate_nodes"); // #387 提案上限 <= 32
}

FateTrace summarize_fate_trace(const FateGraph& graph, const FateSelection& selection) {
    FateTrace trace;
    trace.node_count = graph.nodes.size();
    trace.edge_count = graph.edges.size();
    trace.goal_count = graph.goals.size();
    for (const FateEdge& edge : graph.edges) {
        // 強さが0の辺は依存として数えないため、未証明の数にも含めない
        if (edge.dependency_strength > 0.0 && edge.status == FateEdgeStatus::Unproven) {
            ++trace.unproven_edge_count;
        }
    }
    trace.evaluated_count = selection.evaluated.size();
    for (const FateCandidateScore& score : selection.evaluated) {
        if (score.within_floor) {
            ++trace.within_floor_count;
        }
    }
    trace.stop_reason = selection.stop_reason;
    trace.selected_move_index = selection.move_index;
    return trace;
}

} // namespace kadoka::fate
