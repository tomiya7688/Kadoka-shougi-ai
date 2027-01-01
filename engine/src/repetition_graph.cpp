#include "kadoka/repetition_graph.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace kadoka::shogi {
namespace {

// サイクルが閉じていることを検査する。is_closed_cycle の結果を受け取る。
/*
{
  "責務": { "require_closed_cycle": "サイクルが閉じていることを検査する" },
  "引数": { "closed": "is_closed_cycle の結果" },
  "エラー": { "std::invalid_argument": "閉じていないとき" }
}
*/
void require_closed_cycle(bool closed) {
    if (!closed) {
        throw std::invalid_argument("cycle must be a closed cycle of registered nodes");
    }
}

// 鍵がサイクルの節点に含まれるかを返す。
/*
{
  "責務": { "in_cycle": "鍵がサイクルの節点に含まれるかを調べる" },
  "引数": { "cycle": "サイクルの鍵の並び", "key": "調べる鍵" },
  "戻り値": { "found": "含まれるなら true" }
}
*/
bool in_cycle(std::span<const std::uint64_t> cycle, std::uint64_t key) {
    return std::find(cycle.begin(), cycle.end(), key) != cycle.end();
}

} // namespace

// 局面の節点を登録する。
void RepetitionGraph::add_node(std::uint64_t key, Color side_to_move) {
    const auto found = nodes_.find(key);
    if (found == nodes_.end()) {
        nodes_.emplace(key, side_to_move);
        return;
    }
    if (found->second != side_to_move) {
        throw std::invalid_argument("node already registered with a different side to move");
    }
}

// 着手の辺を登録する。
void RepetitionGraph::add_edge(std::uint64_t from, std::uint64_t to, std::uint32_t move) {
    if (!contains(from) || !contains(to)) {
        throw std::invalid_argument("both ends of an edge must be registered nodes");
    }
    auto& edges = out_edges_[from];
    const bool duplicate = std::any_of(edges.begin(), edges.end(),
                                       [&](const GraphEdge& edge) { return edge.to == to && edge.move == move; });
    if (duplicate) {
        throw std::invalid_argument("duplicate edge");
    }
    edges.push_back(GraphEdge{from, to, move});
}

// 鍵の節点が登録されているかを返す。
bool RepetitionGraph::contains(std::uint64_t key) const {
    return nodes_.find(key) != nodes_.end();
}

// 登録されている節点の数を返す。
std::size_t RepetitionGraph::node_count() const {
    return nodes_.size();
}

// 登録されている辺の数を返す。
std::size_t RepetitionGraph::edge_count() const {
    std::size_t count = 0;
    for (const auto& entry : out_edges_) {
        count += entry.second.size();
    }
    return count;
}

// 節点の並びが閉じたサイクルかを返す。
bool RepetitionGraph::is_closed_cycle(std::span<const std::uint64_t> cycle) const {
    if (cycle.size() < 2) {
        return false;
    }
    for (std::size_t i = 0; i < cycle.size(); ++i) {
        for (std::size_t j = i + 1; j < cycle.size(); ++j) {
            if (cycle[i] == cycle[j]) {
                return false;
            }
        }
        if (!contains(cycle[i])) {
            return false;
        }
    }
    for (std::size_t i = 0; i < cycle.size(); ++i) {
        const std::uint64_t next = cycle[(i + 1) % cycle.size()];
        const auto found = out_edges_.find(cycle[i]);
        if (found == out_edges_.end()) {
            return false;
        }
        const bool has_edge = std::any_of(found->second.begin(), found->second.end(),
                                          [next](const GraphEdge& edge) { return edge.to == next; });
        if (!has_edge) {
            return false;
        }
    }
    return true;
}

// サイクルから相手が抜けられる辺（脱出辺）を返す。
std::vector<GraphEdge> RepetitionGraph::escape_edges(std::span<const std::uint64_t> cycle, Color keeper) const {
    require_closed_cycle(is_closed_cycle(cycle));
    std::vector<GraphEdge> result;
    for (const std::uint64_t key : cycle) {
        if (nodes_.at(key) == keeper) {
            continue;
        }
        const auto found = out_edges_.find(key);
        if (found == out_edges_.end()) {
            continue;
        }
        for (const GraphEdge& edge : found->second) {
            if (!in_cycle(cycle, edge.to)) {
                result.push_back(edge);
            }
        }
    }
    return result;
}

// サイクルへ外から入る辺（入口辺）を返す。
std::vector<GraphEdge> RepetitionGraph::entry_edges(std::span<const std::uint64_t> cycle) const {
    require_closed_cycle(is_closed_cycle(cycle));
    std::vector<GraphEdge> result;
    for (const auto& entry : out_edges_) {
        if (in_cycle(cycle, entry.first)) {
            continue;
        }
        for (const GraphEdge& edge : entry.second) {
            if (in_cycle(cycle, edge.to)) {
                result.push_back(edge);
            }
        }
    }
    return result;
}

} // namespace kadoka::shogi
