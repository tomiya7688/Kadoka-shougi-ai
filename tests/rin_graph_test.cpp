#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/rin_graph/graph_builder.hpp"
#include "kadoka/rin_graph/graph_diagnostics.hpp"
#include "kadoka/rin_graph/graph_policy_value.hpp"
#include "kadoka/rin_graph/relation_edges.hpp"
#include "kadoka/rin_graph/relational_gnn.hpp"
#include "kadoka/rin_graph/rin_analysis.hpp"
#include "kadoka/rin_graph/rin_engine.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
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
        if (a.type != b.type || a.color != b.color || a.piece_type != b.piece_type || a.square != b.square ||
            a.count != b.count)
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
    assert(graph.schema_version == "rin_graph_schema_v1");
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

/* {
  "責務": { "test_diagnostics": "メッセージ距離・over-smoothing 指標・関係別の寄与を確認する" },
  "処理": [
    "同じ埋め込みの距離が0になることを確認する",
    "既知の2点の距離と、次元の不一致の例外を確認する",
    "駒打ちの辺が無い局面では駒打ち関係の寄与が厳密に0になり、隣接関係の寄与は正になることを確認する"
  ],
  "副作用": { "なし": "テスト内の局面と設定だけを使う" }
}
*/
void test_diagnostics() {
    const PositionGraph graph = build_position_graph(Position::startpos());
    RelationalGnnConfig config;
    config.seed = 3;
    const NodeEmbeddings embeddings = RelationalGnn(config).encode(graph);

    assert(embedding_distance(embeddings, embeddings) == 0.0);
    assert(mean_pairwise_distance({{0.0F, 0.0F}}) == 0.0);
    assert(std::abs(mean_pairwise_distance({{0.0F, 0.0F}, {3.0F, 4.0F}}) - 5.0) < 1e-9);
    assert(std::abs(embedding_distance({{0.0F, 0.0F}}, {{3.0F, 4.0F}}) - 5.0) < 1e-9);

    bool dimension_mismatch_rejected = false;
    try {
        (void)embedding_distance({{0.0F, 0.0F}}, {{0.0F}});
    } catch (const std::invalid_argument&) {
        dimension_mismatch_rejected = true;
    }
    assert(dimension_mismatch_rejected);

    // 駒打ちの辺は持駒が無い startpos では作られない（Issue #403 の寄与は 0 になる）。
    assert(count_edges(graph, EdgeType::HandCanDrop) == 0);
    assert(relation_contribution(graph, config, EdgeType::HandCanDrop) == 0.0);
    assert(relation_contribution(graph, config, EdgeType::Adjacent) > 0.0);
    assert(relation_contribution(graph, config, EdgeType::Occupies) > 0.0);
}

/* {
  "責務": { "count_type": "指定した種類の辺の数を数える（関係辺の試験用）" },
  "引数": { "edges": "対象の辺の列", "type": "数える辺の種類" },
  "戻り値": { "count": "該当する辺の数" }
}
*/
std::size_t count_type(const std::vector<GraphEdge>& edges, EdgeType type) {
    std::size_t count = 0;
    for (const GraphEdge& edge : edges) {
        if (edge.type == type)
            ++count;
    }
    return count;
}

/* {
  "責務": { "has_edge": "指定した種類・始点・終点の辺があるかを調べる" },
  "引数": {
    "edges": "対象の辺の列",
    "type": "辺の種類",
    "source": "始点の添字",
    "target": "終点の添字"
  },
  "戻り値": { "found": "あればtrue" }
}
*/
bool has_edge(const std::vector<GraphEdge>& edges, EdgeType type, std::size_t source, std::size_t target) {
    for (const GraphEdge& edge : edges) {
        if (edge.type == type && edge.source == source && edge.target == target)
            return true;
    }
    return false;
}

/* {
  "責務": { "piece_node": "升にいる駒のノード添字を求める（関係辺の試験用）" },
  "引数": { "graph": "対象のグラフ", "square": "駒のいる升" },
  "戻り値": { "index": "駒ノードの添字。無ければ assert で落ちる" }
}
*/
std::size_t piece_node(const PositionGraph& graph, Square square) {
    for (std::size_t i = kSquareNodeCount; i < graph.nodes.size(); ++i) {
        const GraphNode& node = graph.nodes[i];
        if (node.type == NodeType::Piece && node.square.has_value() && *node.square == square)
            return i;
    }
    assert(false);
    return 0;
}

/* {
  "責務": { "test_relation_edges_rook_and_defense": "平手に近い固定局面で、飛車の利き・遠距離の滑り・守りの辺を確認する" },
  "処理": [
    "先手の飛車を中央に置き、玉の守り・敵玉への利き・盤端の遮蔽を含む局面を使う",
    "辺の数を手計算の値と比べ、代表的な辺の有無を確かめる"
  ],
  "副作用": { "なし": "テスト内の局面だけを使う" }
}
*/
void test_relation_edges_rook_and_defense() {
    // 先手の飛車 5e、先手玉 5i、後手玉 9a（5筋からは外し、手番側が玉を取れない合法な局面にする）。
    const Position position = Position::from_sfen("k8/9/9/9/4R4/9/9/9/4K4 b - 1");
    const PositionGraph graph = build_position_graph(position);
    const std::vector<GraphEdge> edges = build_relation_edges(position, graph);

    // 飛車の利きは 15 升（5i の味方玉は ATTACKS に入らない）、先手玉は 5 升、後手玉は 3 升。
    assert(count_type(edges, EdgeType::Attacks) == 23);
    // 飛車の遠距離の滑りは 1e-3e, 7e-9e, 5c-5a, 5g・5h と、味方玉 5i への守り 1 本の 12 本。
    assert(count_type(edges, EdgeType::SlidingRay) == 12);
    assert(count_type(edges, EdgeType::Defends) == 1);
    // 盤端で止まる射線は遮られたとは言えないので BLOCKS_RAY は作らない。
    assert(count_type(edges, EdgeType::BlocksRay) == 0);

    const std::size_t rook = piece_node(graph, Square{5, 5});
    const std::size_t black_king = piece_node(graph, Square{5, 9});
    assert(has_edge(edges, EdgeType::Attacks, rook, square_node_index(Square{5, 1})));
    assert(!has_edge(edges, EdgeType::Attacks, rook, square_node_index(Square{5, 9})));
    assert(has_edge(edges, EdgeType::Attacks, piece_node(graph, Square{9, 1}), square_node_index(Square{8, 2})));
    assert(has_edge(edges, EdgeType::Defends, rook, black_king));
    assert(has_edge(edges, EdgeType::SlidingRay, rook, square_node_index(Square{5, 9})));
    assert(has_edge(edges, EdgeType::SlidingRay, rook, square_node_index(Square{1, 5})));
    assert(!has_edge(edges, EdgeType::SlidingRay, rook, square_node_index(Square{4, 5})));
}

/* {
  "責務": { "test_relation_edges_blocker_and_enemy_target": "遮蔽駒の辺と、敵駒への利きの辺を確認する" },
  "処理": [
    "先手の飛車 1i の上に後手の金 1g が、右に先手玉 5i があり、両方が射線を止める",
    "敵駒への利きは ATTACKS に入り、遮蔽駒から飛車への BLOCKS_RAY が2本できることを確かめる"
  ],
  "副作用": { "なし": "テスト内の局面だけを使う" }
}
*/
void test_relation_edges_blocker_and_enemy_target() {
    // 先手の飛車 1i、後手の金 1g、先手玉 5i、後手玉 5a。
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/8g/9/4K3R b - 1");
    const PositionGraph graph = build_position_graph(position);
    const std::vector<GraphEdge> edges = build_relation_edges(position, graph);

    // 利き: 飛車 5（1h・1g の敵金・2i〜4i）、先手玉 5、後手玉 5、後手金 4（1h・2h・2g・1f）。
    assert(count_type(edges, EdgeType::Attacks) == 19);
    // 飛車の遠距離の滑り: 1g、3i、4i と、味方玉 5i への守り。
    assert(count_type(edges, EdgeType::SlidingRay) == 4);
    assert(count_type(edges, EdgeType::Defends) == 1);
    // 1g の金が上の射線を、5i の玉が右の射線を止める。
    assert(count_type(edges, EdgeType::BlocksRay) == 2);

    const std::size_t rook = piece_node(graph, Square{1, 9});
    const std::size_t gold = piece_node(graph, Square{1, 7});
    const std::size_t black_king = piece_node(graph, Square{5, 9});
    assert(has_edge(edges, EdgeType::Attacks, rook, square_node_index(Square{1, 7})));
    assert(has_edge(edges, EdgeType::Defends, rook, black_king));
    assert(has_edge(edges, EdgeType::BlocksRay, gold, rook));
    assert(has_edge(edges, EdgeType::BlocksRay, black_king, rook));
    assert(!has_edge(edges, EdgeType::BlocksRay, rook, gold));
}

/* {
  "責務": { "test_relation_edges_startpos": "平手の関係辺の数と、手番に依らない決定性を確認する" },
  "処理": [
    "平手の遠距離の滑りと、射線を止める駒の本数を確かめる",
    "手番だけを変えた同じ盤面から同じ関係辺ができることを確かめる",
    "辺が種類・始点・終点の順に並ぶことを確かめる"
  ],
  "副作用": { "なし": "テスト内の局面だけを使う" }
}
*/
void test_relation_edges_startpos() {
    const Position black_to_move = Position::startpos();
    const PositionGraph graph = build_position_graph(black_to_move);
    const std::vector<GraphEdge> edges = build_relation_edges(black_to_move, graph);

    // 遠距離の滑りは両陣で7本ずつ。飛の横の空升4本（4h〜7h）と味方角8hへの守り、香の2段目（1g・9g）への守り2本。
    assert(count_type(edges, EdgeType::SlidingRay) == 14);
    // 射線を止める駒は両陣で5本ずつ（先手: 2h飛の上（2g）と右（8h角）、8h角の左上（7g）、1i・9i香の前（1g・9g））。
    assert(count_type(edges, EdgeType::BlocksRay) == 10);

    const Position white_to_move =
        Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
    const std::vector<GraphEdge> white_edges = build_relation_edges(white_to_move, build_position_graph(white_to_move));
    assert(white_edges.size() == edges.size());
    for (std::size_t i = 0; i < edges.size(); ++i) {
        assert(white_edges[i].type == edges[i].type);
        assert(white_edges[i].source == edges[i].source);
        assert(white_edges[i].target == edges[i].target);
    }
    for (std::size_t i = 1; i < edges.size(); ++i) {
        const auto previous = std::tie(edges[i - 1].type, edges[i - 1].source, edges[i - 1].target);
        const auto current = std::tie(edges[i].type, edges[i].source, edges[i].target);
        assert(previous < current);
    }
}

/* {
  "責務": { "test_relation_edges_rejects_mismatched_graph": "局面と別の局面のグラフを渡すと拒否する" },
  "処理": ["駒の無い升に駒がある局面を、平手のグラフと組み合わせて例外になることを確かめる"],
  "副作用": { "なし": "テスト内の局面だけを使う" }
}
*/
void test_relation_edges_rejects_mismatched_graph() {
    const Position position = Position::from_sfen("4k4/9/9/9/4R4/9/9/9/4K4 b - 1");
    bool rejected = false;
    try {
        (void)build_relation_edges(position, build_position_graph(Position::startpos()));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/* {
  "責務": { "test_hand_count_and_pooling": "持駒の枚数が特徴量に反映され、3方式の pooling が確率を返すことを確認する" }
}
*/
void test_hand_count_and_pooling() {
    const PositionGraph one = build_full_graph(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b p 1"));
    const PositionGraph three = build_full_graph(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 3p 1"));
    assert(build_node_features(one) != build_node_features(three));

    const RinConfig config;
    const NodeEmbeddings embeddings = RelationalGnn(config.gnn).encode(three);
    const GraphPolicyValueHead head(config.gnn.hidden_dim, config.gnn.seed, config.gnn.init_scale);
    for (const ValuePooling pooling : {ValuePooling::Mean, ValuePooling::Attention, ValuePooling::SideAware}) {
        const std::array<float, 3> wdl = head.value_wdl(three, embeddings, pooling);
        assert(std::abs(wdl[0] + wdl[1] + wdl[2] - 1.0F) < 1.0e-5F);
    }
}

/* {
  "責務": { "test_challenge_suite": "7課題の辺の有無と、関係の寄与が正になることを確認する" }
}
*/
void test_challenge_suite() {
    const RinConfig config;
    assert(rin_challenge_suite().size() == 7);
    for (const ChallengeCase& challenge : rin_challenge_suite()) {
        const ChallengeResult result = run_challenge(challenge, config.gnn);
        if (!result.represented || !(result.contribution > 0.0))
            std::fprintf(stderr, "challenge failed: %.*s\n", static_cast<int>(challenge.name.size()),
                         challenge.name.data());
        assert(result.represented);
        assert(result.contribution > 0.0);
    }
}

/* {
  "責務": { "test_engine_layers": "Pure の4構成が合法手を決定的に返し、終局と制限を扱うことを確認する" }
}
*/
void test_engine_layers() {
    const Position position = Position::from_sfen("4k4/9/4G4/9/9/9/9/9/4K4 b - 1");
    const std::vector<Move> legal = generate_legal_moves(position);
    SearchLimits limits;
    limits.depth_limit = 1;
    for (const RinPreset& preset : rin_pure_presets()) {
        const auto config = rin_config_from_preset(preset.machine_name);
        assert(config.has_value());
        RinEngine engine(*config);
        const SearchResult first = engine.search(position, limits);
        const SearchResult second = engine.search(position, limits);
        assert(first.action == EngineAction::Move);
        const auto same = [&](const Move& move) {
            return move.from == first.best_move.from && move.to == first.best_move.to &&
                   move.drop_piece == first.best_move.drop_piece && move.promote == first.best_move.promote;
        };
        assert(std::any_of(legal.begin(), legal.end(), same));
        assert(same(second.best_move));
    }
    assert(!rin_config_from_preset("unknown").has_value());

    RinConfig full;
    full.layer = RinLayer::Full;
    RinEngine engine(full);
    SearchLimits narrow;
    narrow.node_limit = 1;
    const SearchResult limited = engine.search(position, narrow);
    assert(limited.nodes <= 1);
    assert(limited.info == "rin_full stop=node_limit");

    // 頭金の詰み。後手に合法手が無いので投了し、手番側の value は -1 になる。
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    assert(engine.search(mated, limits).action == EngineAction::Resign);
    assert(engine.value_for_mover(mated) == -1.0);
}

/* {
  "責務": { "test_depth_and_dashboard": "実効ランクの既知の値、層数の掃引、Dashboard の項目を確認する" }
}
*/
void test_depth_and_dashboard() {
    assert(effective_rank({{1.0F, 0.0F}, {-1.0F, 0.0F}}) == 1.0);
    assert(std::abs(effective_rank({{1.0F, 0.0F}, {-1.0F, 0.0F}, {0.0F, 1.0F}, {0.0F, -1.0F}}) - 2.0) < 1.0e-9);
    assert(effective_rank({{1.0F}, {1.0F}}) == 0.0);

    const RinConfig config;
    const Position position = Position::startpos();
    const auto samples = depth_sweep(build_full_graph(position), config.gnn);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        assert(samples[i].layers == 2 * (i + 1));
        assert(samples[i].effective_rank >= 0.0);
        assert(samples[i].effective_rank <= static_cast<double>(config.gnn.hidden_dim));
    }
    const std::string json = rin_dashboard_json(position, config.gnn);
    for (const char* key : {"\"nodes\"", "\"KING_RELATION\"", "\"ablation\"", "\"depth\"", "\"latency_us\"",
                            "\"rating\"", "\"overlays\""})
        assert(json.find(key) != std::string::npos);
}

int main() {
    test_startpos_graph();
    test_graph_is_deterministic();
    test_drop_edges();
    test_square_index();
    test_gnn_encode();
    test_invalid_config();
    test_policy_value();
    test_drop_move_scoring();
    test_diagnostics();
    test_relation_edges_rook_and_defense();
    test_relation_edges_blocker_and_enemy_target();
    test_relation_edges_startpos();
    test_relation_edges_rejects_mismatched_graph();
    test_hand_count_and_pooling();
    test_challenge_suite();
    test_engine_layers();
    test_depth_and_dashboard();
    return 0;
}
