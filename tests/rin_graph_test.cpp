#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/rin_graph/graph_builder.hpp"
#include "kadoka/rin_graph/graph_policy_value.hpp"
#include "kadoka/rin_graph/relational_gnn.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::rin;

namespace {

/* {
  "責務": { "count_edges": "指定した種類の辺の数を数える" },
  "引数": { "graph": "対象のグラフ", "type": "数える辺の種類" },
  "戻り値": { "count": "該当する辺の数" }
}
*/
std::size_t count_edges(const PositionGraph& graph, EdgeType type) {
    std::size_t count = 0;
    for (const GraphEdge& edge : graph.edges) {
        if (edge.type == type)
            ++count;
    }
    return count;
}

/* {
  "責務": { "same_graph": "2つのグラフのノードと辺が同じ順序・同じ内容か比べる" },
  "引数": { "lhs": "比較する一方", "rhs": "比較するもう一方" },
  "戻り値": { "same": "同じならtrue" }
}
*/
bool same_graph(const PositionGraph& lhs, const PositionGraph& rhs) {
    if (lhs.nodes.size() != rhs.nodes.size() || lhs.edges.size() != rhs.edges.size())
        return false;
    for (std::size_t i = 0; i < lhs.nodes.size(); ++i) {
        const GraphNode& a = lhs.nodes[i];
        const GraphNode& b = rhs.nodes[i];
        if (a.type != b.type || a.color != b.color || a.piece_type != b.piece_type || a.square != b.square)
            return false;
    }
    for (std::size_t i = 0; i < lhs.edges.size(); ++i) {
        const GraphEdge& a = lhs.edges[i];
        const GraphEdge& b = rhs.edges[i];
        if (a.type != b.type || a.source != b.source || a.target != b.target)
            return false;
    }
    return true;
}

/* {
  "責務": { "test_startpos_graph": "平手局面の固定構造（ノード数・辺数・持駒バケットの位置）を確認する" },
  "処理": ["升81・駒40・持駒14のノード数を確認する", "8近傍の有向辺544本と駒の占有辺40本を確認する"],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_startpos_graph() {
    const PositionGraph graph = build_position_graph(Position::startpos());
    assert(graph.schema_version == "rin_graph_schema_v0");
    assert(graph.nodes.size() == 81 + 40 + 14);
    assert(graph.side_to_move == Color::Black);
    /* { "補足": "9x9 の8近傍は無向で272組、両向きで544本" } */
    assert(count_edges(graph, EdgeType::Adjacent) == 544);
    assert(count_edges(graph, EdgeType::Occupies) == 40);
    /* { "補足": "平手は持駒が無いので駒打ちの辺は無い" } */
    assert(count_edges(graph, EdgeType::HandCanDrop) == 0);
    assert(hand_bucket_node_index(graph, Color::Black, PieceType::Pawn) == 121);
    assert(hand_bucket_node_index(graph, Color::White, PieceType::Rook) == 134);
}

/* {
  "責務": { "test_graph_is_deterministic": "同じ局面から作ったグラフが順序まで一致することを確認する" },
  "処理": ["平手と持駒のある局面をそれぞれ2回ずつ作って比べる"],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_graph_is_deterministic() {
    const Position startpos = Position::startpos();
    assert(same_graph(build_position_graph(startpos), build_position_graph(startpos)));
    const Position with_hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
    assert(same_graph(build_position_graph(with_hand), build_position_graph(with_hand)));
}

/* {
  "責務": { "test_drop_edges": "手番側の合法な駒打ちだけが持駒バケットから升への辺になることを確認する" },
  "処理": ["先手が歩を持つ局面で、HAND_CAN_DROP の始点が先手の歩の持駒バケットだけであることを確認する", "一段目への歩打ちが無いことを確認する"],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_drop_edges() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
    const PositionGraph graph = build_position_graph(position);
    const std::uint32_t pawn_bucket =
        static_cast<std::uint32_t>(hand_bucket_node_index(graph, Color::Black, PieceType::Pawn));
    const std::size_t drops = count_edges(graph, EdgeType::HandCanDrop);
    assert(drops > 0);
    for (const GraphEdge& edge : graph.edges) {
        if (edge.type != EdgeType::HandCanDrop)
            continue;
        assert(edge.source == pawn_bucket);
        /* { "補足": "歩は一段目に打てないので、升の段は0以外（rank 2 以降）" } */
        assert(edge.target / 9U != 0U);
    }
}

/* {
  "責務": { "test_square_index": "升の座標と升ノードの添字の対応を確認する" },
  "処理": ["左上・右下・中央の添字を確認する", "盤の外の座標で例外になることを確認する"],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_square_index() {
    assert(square_node_index(Square{1, 1}) == 0);
    assert(square_node_index(Square{9, 9}) == 80);
    assert(square_node_index(Square{5, 5}) == 40);
    bool thrown = false;
    try {
        (void)square_node_index(Square{10, 1});
    } catch (const std::out_of_range&) {
        thrown = true;
    }
    assert(thrown);
}

/* {
  "責務": { "test_gnn_encode": "埋め込みの大きさ・有界性・決定性と、関係の ablation による変化を確認する" },
  "処理": [
    "全ノードの埋め込みが隠れ次元で、tanh の範囲に収まることを確認する",
    "同じ設定・同じ局面では結果が一致することを確認する",
    "関係を無効にすると結果が変わることを確認する"
  ],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_gnn_encode() {
    const PositionGraph graph = build_position_graph(Position::startpos());
    RelationalGnnConfig config;
    config.seed = 7;
    const RelationalGnn gnn(config);
    const NodeEmbeddings first = gnn.encode(graph);
    const NodeEmbeddings second = gnn.encode(graph);
    assert(first.size() == graph.nodes.size());
    for (const std::vector<float>& row : first) {
        assert(row.size() == config.hidden_dim);
        for (const float value : row) {
            assert(std::isfinite(value));
            assert(value >= -1.0F && value <= 1.0F);
        }
    }
    assert(first == second);

    RelationalGnnConfig self_only = config;
    self_only.relation_enabled = {false, false, false};
    const NodeEmbeddings ablated = RelationalGnn(self_only).encode(graph);
    assert(ablated != first);
}

/* {
  "責務": { "test_each_relation_ablation": "関係の種類を1つずつ無効にすると、その関係の寄与だけが埋め込みに現れることを確認する（Issue #403 の relation ablations）" },
  "処理": [
    "駒打ちのある局面で、全関係を有効にした埋め込みを基準にする",
    "関係を1種類だけ無効にした設定を3通り作り、各々が基準と異なる埋め込みを返すことを確認する",
    "全関係を無効にした設定が、どの1関係だけ無効にした設定とも一致しないことを確認する"
  ],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_each_relation_ablation() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
    const PositionGraph graph = build_position_graph(position);
    assert(count_edges(graph, EdgeType::HandCanDrop) > 0);
    assert(count_edges(graph, EdgeType::Occupies) > 0);
    assert(count_edges(graph, EdgeType::Adjacent) > 0);

    RelationalGnnConfig config;
    config.seed = 11;
    const NodeEmbeddings full = RelationalGnn(config).encode(graph);

    for (std::size_t relation = 0; relation < kEdgeTypeCount; ++relation) {
        RelationalGnnConfig only_this_off = config;
        only_this_off.relation_enabled[relation] = false;
        const NodeEmbeddings ablated = RelationalGnn(only_this_off).encode(graph);
        /* { "補足": "関係を1つ外すと、その関係の辺を持つ升か持駒の埋め込みが基準から変わる" } */
        assert(ablated != full);
    }

    RelationalGnnConfig all_off = config;
    all_off.relation_enabled = {false, false, false};
    const NodeEmbeddings self_only = RelationalGnn(all_off).encode(graph);
    for (std::size_t relation = 0; relation < kEdgeTypeCount; ++relation) {
        RelationalGnnConfig only_this_off = config;
        only_this_off.relation_enabled[relation] = false;
        assert(RelationalGnn(only_this_off).encode(graph) != self_only);
    }
}

/* {
  "責務": { "test_invalid_config": "次元が0の設定を拒否することを確認する" },
  "処理": ["hidden_dim が0の設定で例外になることを確認する"],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_invalid_config() {
    RelationalGnnConfig config;
    config.hidden_dim = 0;
    bool thrown = false;
    try {
        const RelationalGnn gnn(config);
        (void)gnn;
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

/* {
  "責務": { "test_policy_value": "合法手の logit の数・空候補・WDL の正規化を確認する" },
  "処理": [
    "平手の合法手ごとに logit が1つずつ出ることを確認する",
    "空の合法手では空の logit になることを確認する",
    "WDL が3つの確率で合計1になることを確認する",
    "埋め込みの行数が合わない時に例外になることを確認する"
  ],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_policy_value() {
    const Position position = Position::startpos();
    const PositionGraph graph = build_position_graph(position);
    RelationalGnnConfig config;
    const RelationalGnn gnn(config);
    const NodeEmbeddings embeddings = gnn.encode(graph);
    const GraphPolicyValueHead head(config.hidden_dim, 11, 0.1F);

    const std::vector<Move> moves = generate_legal_moves(position);
    assert(!moves.empty());
    const std::vector<float> logits = head.score_moves(graph, embeddings, moves);
    assert(logits.size() == moves.size());
    for (const float logit : logits)
        assert(std::isfinite(logit));

    const std::vector<float> none = head.score_moves(graph, embeddings, std::span<const Move>{});
    assert(none.empty());

    const std::array<float, 3> wdl = head.value_wdl(embeddings);
    const float total = wdl[0] + wdl[1] + wdl[2];
    assert(std::fabs(total - 1.0F) < 1e-5F);
    for (const float probability : wdl)
        assert(probability >= 0.0F && probability <= 1.0F);

    bool thrown = false;
    try {
        (void)head.score_moves(graph, NodeEmbeddings{}, moves);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

/* {
  "責務": { "test_drop_move_scoring": "駒打ちの合法手が持駒バケットを始点として採点できることを確認する" },
  "処理": ["先手が歩を持つ局面の合法手のうち駒打ちを採点し、件数が一致することを確認する"],
  "副作用": { "なし": "テスト内の値だけを使う" }
}
*/
void test_drop_move_scoring() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
    const PositionGraph graph = build_position_graph(position);
    const RelationalGnn gnn(RelationalGnnConfig{});
    const NodeEmbeddings embeddings = gnn.encode(graph);
    const GraphPolicyValueHead head(gnn.hidden_dim(), 3, 0.1F);

    std::vector<Move> drops;
    for (const Move& move : generate_legal_moves(position)) {
        if (move.is_drop())
            drops.push_back(move);
    }
    assert(!drops.empty());
    const std::vector<float> logits = head.score_moves(graph, embeddings, drops);
    assert(logits.size() == drops.size());
}

} // namespace

int main() {
    test_startpos_graph();
    test_graph_is_deterministic();
    test_drop_edges();
    test_square_index();
    test_gnn_encode();
    test_each_relation_ablation();
    test_invalid_config();
    test_policy_value();
    test_drop_move_scoring();
    return 0;
}
