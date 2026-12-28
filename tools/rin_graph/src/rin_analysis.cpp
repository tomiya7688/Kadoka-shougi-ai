#include "kadoka/rin_graph/rin_analysis.hpp"

#include "kadoka/rin_graph/graph_diagnostics.hpp"
#include "kadoka/rin_graph/rin_engine.hpp"

#include <algorithm>
#include <chrono>
#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::rin {

namespace {

/* { "補足": "関係の表示名。EdgeType の値の順に並べる。" } */
constexpr std::array<std::string_view, kEdgeTypeCount> kEdgeNames{
    "ADJACENT", "OCCUPIES", "HAND_CAN_DROP", "ATTACKS", "DEFENDS", "SLIDING_RAY", "BLOCKS_RAY", "KING_RELATION",
};

/* {
  "責務": { "has_edge": "課題の辺がグラフにあるかを調べる" },
  "引数": { "graph": "グラフ", "edge": "升で表した辺" },
  "戻り値": { "found": "あれば true" }
}
*/
bool has_edge(const PositionGraph& graph, const ChallengeEdge& edge) {
    return std::any_of(graph.edges.begin(), graph.edges.end(), [&](const GraphEdge& candidate) {
        if (candidate.type != edge.type)
            return false;
        const GraphNode& source = graph.nodes[candidate.source];
        const GraphNode& target = graph.nodes[candidate.target];
        const bool source_matches = source.type == NodeType::HandBucket || source.square == edge.source;
        return source_matches && target.square == edge.target;
    });
}

} // namespace

/* {
  "責務": { "effective_rank": "共分散の固有値の参加率を返す" },
  "引数": { "embeddings": "埋め込み" },
  "戻り値": { "rank": "実効ランク" },
  "エラー": { "std::invalid_argument": "行の次元が揃っていない時" }
}
*/
double effective_rank(const NodeEmbeddings& embeddings) {
    if (embeddings.empty())
        return 0.0;
    const std::size_t dim = embeddings.front().size();
    std::vector<double> mean(dim, 0.0);
    for (const std::vector<float>& row : embeddings) {
        if (row.size() != dim)
            throw std::invalid_argument("embedding dimensions must match");
        for (std::size_t c = 0; c < dim; ++c)
            mean[c] += row[c] / static_cast<double>(embeddings.size());
    }
    if (embeddings.size() < 2)
        return 0.0;
    /* { "補足": "C は対称なので tr(C C) は全要素の二乗和になる。固有値分解は要らない" } */
    double trace = 0.0;
    double square_sum = 0.0;
    for (std::size_t a = 0; a < dim; ++a) {
        for (std::size_t b = 0; b < dim; ++b) {
            double covariance = 0.0;
            for (const std::vector<float>& row : embeddings)
                covariance += (row[a] - mean[a]) * (row[b] - mean[b]);
            covariance /= static_cast<double>(embeddings.size());
            square_sum += covariance * covariance;
            if (a == b)
                trace += covariance;
        }
    }
    return square_sum > 0.0 ? trace * trace / square_sum : 0.0;
}

/* {
  "責務": { "depth_sweep": "層数 2/4/6/8 の指標を測る" },
  "引数": { "graph": "グラフ", "config": "設定" },
  "戻り値": { "samples": "4件" }
}
*/
std::array<DepthSample, 4> depth_sweep(const PositionGraph& graph, RelationalGnnConfig config) {
    std::array<DepthSample, 4> samples{};
    for (std::size_t i = 0; i < samples.size(); ++i) {
        config.layers = 2 * (i + 1);
        const NodeEmbeddings embeddings = RelationalGnn(config).encode(graph);
        samples[i] = DepthSample{config.layers, mean_pairwise_distance(embeddings), effective_rank(embeddings)};
    }
    return samples;
}

/* {
  "責務": { "edge_type_name": "関係の表示名を返す" },
  "引数": { "type": "関係の種類" },
  "戻り値": { "name": "表示名" }
}
*/
std::string_view edge_type_name(EdgeType type) {
    return kEdgeNames.at(static_cast<std::size_t>(type));
}

/* {
  "責務": { "rin_challenge_suite": "固定の7課題を返す" },
  "戻り値": { "cases": "課題の列" }
}
*/
const std::vector<ChallengeCase>& rin_challenge_suite() {
    static const std::vector<ChallengeCase> cases{
        {"long_sliding_line", "4k4/9/9/9/9/9/9/9/4K3R b - 1", {{EdgeType::SlidingRay, {1, 9}, {1, 1}}}},
        {"blocker_removal",
         "4k4/9/9/9/9/9/8g/9/4K3R b - 1",
         {{EdgeType::BlocksRay, {1, 7}, {1, 9}}, {EdgeType::SlidingRay, {1, 9}, {1, 1}, false}}},
        {"distant_defender", "4k4/9/9/8G/9/9/9/9/4K3R b - 1", {{EdgeType::Defends, {1, 9}, {1, 4}}}},
        {"pin_geometry",
         "8k/4r4/9/9/4G4/9/9/9/4K4 b - 1",
         {{EdgeType::BlocksRay, {5, 5}, {5, 2}}, {EdgeType::Attacks, {5, 2}, {5, 5}}}},
        {"drop_relation", "4k4/9/9/9/9/9/9/9/4K4 b G 1", {{EdgeType::HandCanDrop, {}, {5, 5}}}},
        {"king_attack_graph", "4k4/9/4G4/9/9/9/9/9/4K4 b - 1", {{EdgeType::KingRelation, {5, 3}, {5, 1}}}},
        {"sparse_tactical_relation",
         "k8/9/9/9/9/9/9/9/4K3B w - 1",
         {{EdgeType::SlidingRay, {1, 9}, {9, 1}}, {EdgeType::KingRelation, {1, 9}, {9, 1}}}},
    };
    return cases;
}

/* {
  "責務": { "run_challenge": "課題1件を判定する" },
  "引数": { "challenge": "課題", "config": "設定" },
  "戻り値": { "result": "判定" }
}
*/
ChallengeResult run_challenge(const ChallengeCase& challenge, const RelationalGnnConfig& config) {
    const PositionGraph graph = build_full_graph(Position::from_sfen(challenge.sfen));
    ChallengeResult result{challenge.name, true, 0.0};
    for (const ChallengeEdge& edge : challenge.edges) {
        if (has_edge(graph, edge) != edge.expected)
            result.represented = false;
    }
    if (!challenge.edges.empty())
        result.contribution = relation_contribution(graph, config, challenge.edges.front().type);
    return result;
}

/* {
  "責務": { "rin_dashboard_json": "表示用の値を JSON にする" },
  "引数": { "position": "局面", "config": "設定" },
  "戻り値": { "json": "1行の JSON" }
}
*/
std::string rin_dashboard_json(const Position& position, const RelationalGnnConfig& config) {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const PositionGraph graph = build_full_graph(position);
    const auto built = Clock::now();
    (void)RelationalGnn(config).encode(graph);
    const auto encoded = Clock::now();
    const auto microseconds = [](Clock::duration duration) {
        return std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
    };

    std::array<std::size_t, 3> nodes{};
    for (const GraphNode& node : graph.nodes)
        ++nodes[static_cast<std::size_t>(node.type)];
    std::array<std::size_t, kEdgeTypeCount> edges{};
    for (const GraphEdge& edge : graph.edges)
        ++edges[static_cast<std::size_t>(edge.type)];

    std::ostringstream out;
    out << "{\"schema_version\":\"" << graph.schema_version << "\",\"nodes\":{\"square\":" << nodes[0]
        << ",\"piece\":" << nodes[1] << ",\"hand_bucket\":" << nodes[2] << "},\"edges\":{";
    for (std::size_t r = 0; r < kEdgeTypeCount; ++r)
        out << (r == 0 ? "\"" : ",\"") << kEdgeNames[r] << "\":" << edges[r];
    out << "},\"ablation\":{";
    for (std::size_t r = 0; r < kEdgeTypeCount; ++r)
        out << (r == 0 ? "\"" : ",\"") << kEdgeNames[r]
            << "\":" << relation_contribution(graph, config, static_cast<EdgeType>(r));
    out << "},\"depth\":[";
    bool first = true;
    for (const DepthSample& sample : depth_sweep(graph, config)) {
        out << (first ? "" : ",") << "{\"layers\":" << sample.layers
            << ",\"mean_pairwise_distance\":" << sample.mean_pairwise_distance
            << ",\"effective_rank\":" << sample.effective_rank << "}";
        first = false;
    }
    out << "],\"latency_us\":{\"build\":" << microseconds(built - start)
        << ",\"encode\":" << microseconds(encoded - built) << "},\"rating\":{\"raw\":null,\"full\":null},";
    /* { "補足": "重ね表示は両端が升を持つ辺のうち、隣接と占有を除いたもの（升は [筋, 段]）" } */
    out << "\"overlays\":[";
    first = true;
    for (const GraphEdge& edge : graph.edges) {
        const GraphNode& source = graph.nodes[edge.source];
        const GraphNode& target = graph.nodes[edge.target];
        if (edge.type == EdgeType::Adjacent || edge.type == EdgeType::Occupies || !source.square || !target.square)
            continue;
        out << (first ? "" : ",") << "{\"type\":\"" << edge_type_name(edge.type) << "\",\"from\":["
            << static_cast<int>(source.square->file) << "," << static_cast<int>(source.square->rank) << "],\"to\":["
            << static_cast<int>(target.square->file) << "," << static_cast<int>(target.square->rank) << "]}";
        first = false;
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::shogi::rin
