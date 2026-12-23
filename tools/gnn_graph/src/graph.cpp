#include "kadoka/gnn_graph/graph.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::gnn_graph {

namespace {

/*
{
  "責務": { "square_index": "筋と段から升の頂点添字を求める" },
  "処理": ["1: rank * kBoardFiles + file を返す"],
  "引数": {
    "file": "筋の添字（0から8）",
    "rank": "段の添字（0から8）"
  },
  "戻り値": { "index": "升の頂点添字" },
  "副作用": {},
  "エラー": {},
  "補足": ["呼び出し側が範囲内の筋と段を渡すことを前提とする"]
}
*/
std::size_t square_index(const std::size_t file, const std::size_t rank) {
    return rank * kBoardFiles + file;
}

/*
{
  "責務": { "same_pair": "2本の辺が同じ種類で同じ2頂点を結ぶかを判定する" },
  "処理": [
    "1: 種類が異なれば偽を返す",
    "2: 両端の組を順序を問わず比べる"
  ],
  "引数": {
    "a": "比較する辺",
    "b": "比較する辺"
  },
  "戻り値": { "same": "重複とみなせればtrue" },
  "副作用": {},
  "エラー": {},
  "補足": ["無向の関係として扱うため、始点と終点の入れ替えは同じ辺とみなす"]
}
*/
bool same_pair(const Edge& a, const Edge& b) {
    // 種類が違う辺は、同じ2頂点を結んでも重複とはしない
    if (a.kind != b.kind)
        return false;
    const auto a_low = std::min(a.from, a.to);
    const auto a_high = std::max(a.from, a.to);
    const auto b_low = std::min(b.from, b.to);
    const auto b_high = std::max(b.from, b.to);
    return a_low == b_low && a_high == b_high;
}

} // namespace

Graph make_square_grid() {
    Graph graph;
    graph.vertices.assign(kBoardFiles * kBoardRanks, VertexKind::Square);

    // 各升から、右、下、右下、左下の4方向だけを見て、1組に1本だけ辺を作る
    const std::array<std::pair<int, int>, 4> directions{{{1, 0}, {0, 1}, {1, 1}, {-1, 1}}};
    for (std::size_t rank = 0; rank < kBoardRanks; ++rank) {
        for (std::size_t file = 0; file < kBoardFiles; ++file) {
            for (const auto& [df, dr] : directions) {
                // 符号付きで隣の升を求め、盤の外なら飛ばす
                const auto next_file = static_cast<long long>(file) + df;
                const auto next_rank = static_cast<long long>(rank) + dr;
                if (next_file < 0 || next_file >= static_cast<long long>(kBoardFiles))
                    continue;
                if (next_rank < 0 || next_rank >= static_cast<long long>(kBoardRanks))
                    continue;
                graph.edges.push_back(
                    Edge{square_index(file, rank),
                         square_index(static_cast<std::size_t>(next_file), static_cast<std::size_t>(next_rank)),
                         EdgeKind::Adjacency});
            }
        }
    }
    return graph;
}

std::vector<std::string> inspect_graph(const Graph& graph) {
    std::vector<std::string> issues;
    const auto vertex_count = graph.vertices.size();

    for (std::size_t i = 0; i < graph.edges.size(); ++i) {
        const auto& edge = graph.edges[i];
        // 端点が頂点数の範囲内にあるかを確かめる
        if (edge.from >= vertex_count || edge.to >= vertex_count) {
            issues.push_back("辺 " + std::to_string(i) + " の端点が頂点の範囲外です");
        }
        // 直前までの辺と同じ2頂点・種類の組がないかを確かめる
        for (std::size_t j = 0; j < i; ++j) {
            if (same_pair(graph.edges[j], edge)) {
                issues.push_back("辺 " + std::to_string(i) + " は辺 " + std::to_string(j) + " と重複しています");
                break;
            }
        }
    }
    return issues;
}

std::vector<std::vector<std::size_t>> neighbors(const Graph& graph) {
    const auto issues = inspect_graph(graph);
    if (!issues.empty())
        throw std::invalid_argument("グラフが検査に違反しています: " + issues.front());

    std::vector<std::vector<std::size_t>> adjacency(graph.vertices.size());
    for (const auto& edge : graph.edges) {
        adjacency[edge.from].push_back(edge.to);
        // 自己ループは両端が同じなので、2回目は追加しない
        if (edge.from != edge.to)
            adjacency[edge.to].push_back(edge.from);
    }
    return adjacency;
}

std::vector<std::vector<double>> mean_aggregate(const Graph& graph, const std::vector<std::vector<double>>& features) {
    const auto issues = inspect_graph(graph);
    if (!issues.empty())
        throw std::invalid_argument("グラフが検査に違反しています: " + issues.front());
    if (features.size() != graph.vertices.size())
        throw std::invalid_argument("特徴量の数が頂点数と一致しません");

    // 次元は先頭の頂点に合わせ、全頂点で同じかを確かめる
    const std::size_t dim = features.empty() ? 0 : features.front().size();
    for (const auto& feature : features) {
        if (feature.size() != dim)
            throw std::invalid_argument("特徴量の次元が揃っていません");
    }

    const auto adjacency = neighbors(graph);
    std::vector<std::vector<double>> aggregated(features.size(), std::vector<double>(dim, 0.0));
    for (std::size_t v = 0; v < adjacency.size(); ++v) {
        // 隣接がない頂点は既定の0のまま返す
        if (adjacency[v].empty())
            continue;
        for (const auto u : adjacency[v]) {
            for (std::size_t d = 0; d < dim; ++d)
                aggregated[v][d] += features[u][d];
        }
        const auto count = static_cast<double>(adjacency[v].size());
        for (std::size_t d = 0; d < dim; ++d)
            aggregated[v][d] /= count;
    }
    return aggregated;
}

} // namespace kadoka::gnn_graph
