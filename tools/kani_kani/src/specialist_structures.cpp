#include "kadoka/kani_kani/specialist_structures.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <string>

namespace kadoka::kanikani {

namespace {

// {
//   責務: [check_unit: 0以上1以下で有限な値であることを検査する],
//   引数: [value: 検査する値] [name: 項目名（エラー文に使う）],
//   処理: [1: 有限かつ [0,1] の範囲か確かめる],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外または非有限なら invalid_argument]
// }
void check_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
    }
}

} // namespace

double branch_priority(const BranchSignals& signals) {
    check_unit(signals.uncertainty, "uncertainty");
    check_unit(signals.opponent_plausibility, "opponent_plausibility");
    check_unit(signals.exploiter_success, "exploiter_success");
    check_unit(signals.strategic_importance, "strategic_importance");
    check_unit(signals.novelty, "novelty");
    // 仮の値 #341: 5項の重みは全て1
    return signals.uncertainty + signals.opponent_plausibility + signals.exploiter_success +
           signals.strategic_importance + signals.novelty;
}

std::vector<std::size_t> rank_branches(const std::vector<BranchSignals>& branches) {
    std::vector<double> priorities;
    priorities.reserve(branches.size());
    for (const BranchSignals& branch : branches) {
        priorities.push_back(branch_priority(branch));
    }
    std::vector<std::size_t> order(branches.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    // 同点は添字の小さい順にして、結果を決定的にする
    std::stable_sort(order.begin(), order.end(),
                     [&priorities](std::size_t lhs, std::size_t rhs) { return priorities[lhs] > priorities[rhs]; });
    return order;
}

double branch_coverage(std::size_t covered, std::size_t total) {
    if (total < 1) {
        throw std::invalid_argument("total replies must be at least 1");
    }
    if (covered > total) {
        throw std::invalid_argument("covered replies must not exceed total replies");
    }
    return static_cast<double>(covered) / static_cast<double>(total);
}

void validate_claw_graph(const ClawGraph& graph) {
    for (const ClawEdge& edge : graph.edges) {
        if (edge.from >= graph.nodes.size() || edge.to >= graph.nodes.size()) {
            throw std::invalid_argument("claw graph edge endpoint is out of range");
        }
        if (edge.from == edge.to) {
            throw std::invalid_argument("claw graph must not contain self loops");
        }
    }
}

std::size_t support_degree(const ClawGraph& graph, std::size_t node) {
    validate_claw_graph(graph);
    if (node >= graph.nodes.size()) {
        throw std::invalid_argument("node index is out of range");
    }
    return static_cast<std::size_t>(std::count_if(graph.edges.begin(), graph.edges.end(), [node](const ClawEdge& edge) {
        return edge.kind == ClawEdgeKind::Support && edge.to == node;
    }));
}

std::size_t count_edges(const ClawGraph& graph, ClawEdgeKind kind) {
    validate_claw_graph(graph);
    return static_cast<std::size_t>(std::count_if(graph.edges.begin(), graph.edges.end(),
                                                  [kind](const ClawEdge& edge) { return edge.kind == kind; }));
}

std::vector<std::size_t> rank_specialist_leaderboard(const std::vector<LeaderboardEntry>& entries) {
    std::vector<double> deltas;
    deltas.reserve(entries.size());
    for (const LeaderboardEntry& entry : entries) {
        if (entry.id.empty()) {
            throw std::invalid_argument("leaderboard id must not be empty");
        }
        if (!std::isfinite(entry.rating_specialist) || !std::isfinite(entry.rating_general)) {
            throw std::invalid_argument("leaderboard ratings must be finite");
        }
        deltas.push_back(entry.rating_specialist - entry.rating_general);
    }
    std::vector<std::size_t> order(entries.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    // 同点は添字の小さい順のまま（stable_sort）にして決定的にする
    std::stable_sort(order.begin(), order.end(),
                     [&deltas](std::size_t lhs, std::size_t rhs) { return deltas[lhs] > deltas[rhs]; });
    return order;
}

} // namespace kadoka::kanikani
