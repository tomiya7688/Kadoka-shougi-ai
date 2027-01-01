#include "kadoka/attack.hpp"
#include "kadoka/position.hpp"
#include "kadoka/yukina_fusion/relation_graph.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::yukina_fusion::build_relation_graph;
using kadoka::yukina_fusion::count_edges;
using kadoka::yukina_fusion::kBlackHandNodeId;
using kadoka::yukina_fusion::kFirstPieceNodeId;
using kadoka::yukina_fusion::kWhiteHandNodeId;
using kadoka::yukina_fusion::NodeKind;
using kadoka::yukina_fusion::RelationGraph;
using kadoka::yukina_fusion::RelationKind;
using kadoka::yukina_fusion::square_node_id;

/*
{
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "count_of_kind: 関係グラフ中で、指定した種類の辺の数を数える（試験用の短縮名）",
  "処理": ["count_edges に委譲する"],
  "引数": { "graph": "対象の関係グラフ", "kind": "辺の種類" },
  "戻り値": { "count": "一致した辺の数" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t count_of_kind(const RelationGraph& graph, const RelationKind kind) {
    return count_edges(graph, kind);
}

/*
{
  "責務": "count_from_piece_at: 指定した升の駒ノードを始点とする、指定した種類の辺の数を数える（玉などの他の駒の辺を除くため）",
  "処理": ["升に居る駒ノードを探し、その駒を始点とする辺の数を返す"],
  "引数": { "graph": "対象の関係グラフ", "square_id": "駒の居る升ID（0から80）", "kind": "数える辺の種類" },
  "戻り値": { "count": "その駒を始点とする一致した辺の数" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "升に駒ノードが無いとき" }
}
*/
std::size_t count_from_piece_at(const RelationGraph& graph, const std::uint32_t square_id, const RelationKind kind) {
    for (std::uint32_t node = kFirstPieceNodeId; node < graph.nodes.size(); ++node) {
        const auto& info = graph.nodes[node];
        if (info.kind != NodeKind::Piece || info.square != square_id)
            continue;
        std::size_t count = 0;
        for (const auto& edge : graph.edges) {
            if (edge.kind == kind && edge.from == node)
                ++count;
        }
        return count;
    }
    throw std::runtime_error("piece node not found at square " + std::to_string(square_id));
}

/*
{
  "責務": "attacked_squares_by: 関係グラフから、指定した色の駒が利きを向ける升の集合を求める",
  "処理": [
    "Attack と Sliding の辺は、始点の駒の色が一致すれば終点の升を塞ぐ",
    "Defense の辺は、終点の駒ノードの升を塞ぐ",
    "Occupy と Hand の辺は利きに含めない"
  ],
  "引数": { "graph": "対象の関係グラフ", "color": "利きを求める駒の色" },
  "戻り値": { "attacked": "升ID（0から80）ごとに、利きが届くならtrue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::array<bool, 81> attacked_squares_by(const RelationGraph& graph, const Color color) {
    std::array<bool, 81> attacked{};
    for (const auto& edge : graph.edges) {
        if (edge.kind == RelationKind::Attack || edge.kind == RelationKind::Sliding) {
            const auto& from = graph.nodes.at(edge.from);
            if (from.kind == NodeKind::Piece && from.color == color)
                attacked.at(edge.to) = true;
        } else if (edge.kind == RelationKind::Defense) {
            const auto& from = graph.nodes.at(edge.from);
            if (from.kind == NodeKind::Piece && from.color == color)
                attacked.at(graph.nodes.at(edge.to).square) = true;
        }
    }
    return attacked;
}

/*
{
  "責務": "test_startpos_node_and_edge_counts: 平手初期局面の固定IDのノードと、配置の辺の数を確かめる",
  "処理": [
    "ノード数が升81と持駒2と駒40の計123であることを確かめる",
    "持駒ノードが固定IDにあることを確かめる",
    "Occupy 辺が駒の数の40であり、持駒がないので Hand 辺は0であることを確かめる"
  ],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_startpos_node_and_edge_counts() {
    const RelationGraph graph = build_relation_graph(Position::startpos());
    require(graph.nodes.size() == 123, "startpos must have 81 squares + 2 hands + 40 pieces");
    require(graph.nodes[kBlackHandNodeId].kind == NodeKind::Hand, "node 81 must be the black hand node");
    require(graph.nodes[kBlackHandNodeId].color == Color::Black, "node 81 must belong to black");
    require(graph.nodes[kWhiteHandNodeId].color == Color::White, "node 82 must belong to white");
    require(graph.nodes[kFirstPieceNodeId].kind == NodeKind::Piece, "node 83 must be the first piece node");
    require(count_of_kind(graph, RelationKind::Occupy) == 40, "startpos must have 40 occupy edges");
    require(count_of_kind(graph, RelationKind::Hand) == 0, "startpos has no hand edges");
}

/*
{
  "責務": "test_square_node_id_layout: 升ノードIDが Core の盤面添字と一致し、盤外を拒否することを確かめる",
  "処理": [
    "（1一）が0、（9九）が80、（5五）が40であることを確かめる",
    "筋0の升が invalid_argument になることを確かめる"
  ],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_square_node_id_layout() {
    require(square_node_id(Square{1, 1}) == 0, "file 1 rank 1 must be id 0");
    require(square_node_id(Square{9, 9}) == 80, "file 9 rank 9 must be id 80");
    require(square_node_id(Square{5, 5}) == 40, "file 5 rank 5 must be id 40");
    bool thrown = false;
    try {
        (void)square_node_id(Square{0, 1});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "square outside the board must be rejected");
}

/*
{
  "責務": "test_rook_on_empty_board_slides_sixteen_squares: 空盤の飛車が4方向の飛び筋で16升に利くことを確かめる",
  "処理": ["飛車を五五に置き、Sliding 辺が16、Attack と Defense が0であることを確かめる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_rook_on_empty_board_slides_sixteen_squares() {
    const Position position = Position::from_sfen("8k/9/9/9/4R4/9/9/9/8K b - 1");
    const RelationGraph graph = build_relation_graph(position);
    require(count_of_kind(graph, RelationKind::Sliding) == 16, "rook on empty board must slide to 16 squares");
    require(count_from_piece_at(graph, 40, RelationKind::Attack) == 0, "rook has no one-step attacks here");
    require(count_of_kind(graph, RelationKind::Defense) == 0, "no own piece is in reach");
}

/*
{
  "責務": "test_lance_slides_forward_only: 先手の香が前方（段が減る向き）の8升だけに利くことを確かめる",
  "処理": ["九一の香の位置から Sliding 辺が8であることを確かめる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_lance_slides_forward_only() {
    const Position position = Position::from_sfen("8k/9/9/9/9/9/9/9/L7K b - 1");
    const RelationGraph graph = build_relation_graph(position);
    require(count_of_kind(graph, RelationKind::Sliding) == 8, "black lance on file 9 must slide up to rank 1");
}

/*
{
  "責務": "test_ray_stops_at_own_piece_with_defense: 飛び筋が味方の駒で止まり、その駒を守りの辺で結ぶことを確かめる",
  "処理": [
    "五五の飛車の上に、五三の味方の歩を置く",
    "上方向の飛び筋は五四だけ（Sliding 1）、五三は Defense 1 になることを確かめる",
    "残りの3方向は Sliding 12 になり、合計 Sliding が13であることを確かめる"
  ],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_ray_stops_at_own_piece_with_defense() {
    const Position position = Position::from_sfen("8k/9/4P4/9/4R4/9/9/9/8K b - 1");
    const RelationGraph graph = build_relation_graph(position);
    require(count_of_kind(graph, RelationKind::Defense) == 1, "rook must defend the pawn in its upward ray");
    require(count_of_kind(graph, RelationKind::Sliding) == 13, "rook must slide 13 squares before blockers");
    require(count_from_piece_at(graph, 22, RelationKind::Attack) == 1, "the black pawn attacks one square forward");
}

/*
{
  "責務": "test_horse_and_dragon_rays: 馬は斜めの飛び筋と縦横の一手、龍は縦横の飛び筋と斜めの一手を持つことを確かめる",
  "処理": [
    "馬（五五）は Sliding 15・Attack 4・Defense 1（九一の味方の玉で止まる）になることを確かめる",
    "龍（五五）は Sliding 16・Attack 4・Defense 0になることを確かめる"
  ],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_horse_and_dragon_rays() {
    const RelationGraph horse = build_relation_graph(Position::from_sfen("8k/9/9/9/4+B4/9/9/9/8K b - 1"));
    require(count_of_kind(horse, RelationKind::Sliding) == 15, "horse diagonal rays must reach 15 squares");
    require(count_from_piece_at(horse, 40, RelationKind::Attack) == 4, "horse one-step orthogonal moves must be 4");
    require(count_of_kind(horse, RelationKind::Defense) == 1, "horse must defend its own king at the end of a ray");

    const RelationGraph dragon = build_relation_graph(Position::from_sfen("8k/9/9/9/4+R4/9/9/9/8K b - 1"));
    require(count_of_kind(dragon, RelationKind::Sliding) == 16, "dragon orthogonal rays must reach 16 squares");
    require(count_from_piece_at(dragon, 40, RelationKind::Attack) == 4, "dragon one-step diagonal moves must be 4");
    require(count_of_kind(dragon, RelationKind::Defense) == 0, "no own piece is in the dragon's reach");
}

/*
{
  "責務": "test_pawn_direction_depends_on_color: 先手の歩は段が減る向き、後手の歩は段が増える向きに利くことを確かめる",
  "処理": [
    "先手の歩（五五）は五四（升ID 31）に Attack を持つ",
    "後手の歩（五五）は五六（升ID 49）に Attack を持つ"
  ],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_pawn_direction_depends_on_color() {
    const RelationGraph black = build_relation_graph(Position::from_sfen("8k/9/9/9/4P4/9/9/9/8K b - 1"));
    const auto black_attacked = attacked_squares_by(black, Color::Black);
    require(black_attacked.at(31), "black pawn on 5five must attack 5four");
    require(!attacked_squares_by(black, Color::White).at(49), "white must not attack 5six here");

    const RelationGraph white = build_relation_graph(Position::from_sfen("8k/9/9/9/4p4/9/9/9/8K b - 1"));
    require(attacked_squares_by(white, Color::White).at(49), "white pawn on 5five must attack 5six");
}

/*
{
  "責務": "test_hand_edges_only_for_side_with_pieces_in_hand: 持駒のある色だけに、空の升への Hand 辺が張られることを確かめる",
  "処理": [
    "先手が歩を1枚持つ局面は、玉2枚を除く79升へ先手の持駒から辺が出る",
    "後手が歩を2枚持つ局面は、後手の持駒から79升へ辺が出て、先手の持駒からは出ない"
  ],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_hand_edges_only_for_side_with_pieces_in_hand() {
    const RelationGraph black = build_relation_graph(Position::from_sfen("8k/9/9/9/9/9/9/9/8K b P 1"));
    std::size_t black_hand_edges = 0;
    std::size_t white_hand_edges = 0;
    for (const auto& edge : black.edges) {
        if (edge.kind != RelationKind::Hand)
            continue;
        if (edge.from == kBlackHandNodeId)
            ++black_hand_edges;
        if (edge.from == kWhiteHandNodeId)
            ++white_hand_edges;
    }
    require(black_hand_edges == 79, "black hand must reach the 79 empty squares");
    require(white_hand_edges == 0, "white has no hand, so it must have no hand edges");

    const RelationGraph white = build_relation_graph(Position::from_sfen("8k/9/9/9/9/9/9/9/8K b 2p 1"));
    std::size_t white_hand = 0;
    std::size_t black_hand = 0;
    for (const auto& edge : white.edges) {
        if (edge.kind != RelationKind::Hand)
            continue;
        if (edge.from == kWhiteHandNodeId)
            ++white_hand;
        if (edge.from == kBlackHandNodeId)
            ++black_hand;
    }
    require(white_hand == 79, "white hand must reach the 79 empty squares");
    require(black_hand == 0, "black has no hand, so it must have no hand edges");
}

/*
{
  "責務": "test_attacks_match_core_is_square_attacked: グラフの利きが Core の is_square_attacked と全升・両色で一致することを確かめる",
  "処理": [
    "平手、飛び駒と守りを含む局面、持駒のある局面の3つで、全81升と両色を比べる",
    "一致しない升があれば、局面と升IDを報告する"
  ],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_attacks_match_core_is_square_attacked() {
    const std::array<std::string, 4> sfens{
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
        "8k/9/4P4/9/4R4/9/9/9/8K b - 1",
        "8k/9/9/9/4+B4/9/9/9/8K w 2p 1",
        "l6nl/5+P1gk/2np1S3/p1p4Pp/3P2Sp1/1PPb2P1P/P5GS1/R8/LN4bKL w GR5pnsg 1",
    };
    for (const std::string& sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        const RelationGraph graph = build_relation_graph(position);
        for (const Color color : {Color::Black, Color::White}) {
            const auto attacked = attacked_squares_by(graph, color);
            for (std::uint32_t id = 0; id < 81; ++id) {
                const Square square{static_cast<std::uint8_t>(id % 9 + 1), static_cast<std::uint8_t>(id / 9 + 1)};
                const bool core = kadoka::shogi::is_square_attacked(position, square, color);
                require(core == attacked.at(id), "graph attacks must match Core is_square_attacked for " + sfen);
            }
        }
    }
}

/*
{
  "責務": "test_relation_kind_names: 辺の種類の識別名が期待どおりであることを確かめる",
  "処理": ["5種類の識別名を比べる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_relation_kind_names() {
    using kadoka::yukina_fusion::relation_kind_name;
    require(relation_kind_name(RelationKind::Occupy) == "occupy", "occupy name");
    require(relation_kind_name(RelationKind::Attack) == "attack", "attack name");
    require(relation_kind_name(RelationKind::Sliding) == "sliding", "sliding name");
    require(relation_kind_name(RelationKind::Defense) == "defense", "defense name");
    require(relation_kind_name(RelationKind::Hand) == "hand", "hand name");
}

} // namespace

/*
{
  "責務": "kadoka_yukina_relation_graph_test の入口。全テストを実行し、失敗があれば終了コード1を返す",
  "処理": ["各テストを順に実行する", "失敗理由を標準エラーへ出す"],
  "引数": { "argc": "未使用", "argv": "未使用" },
  "戻り値": { "exit_code": "全て成功なら0、失敗なら1" },
  "副作用": "失敗時に標準エラーへ出力する",
  "エラー": "例外は捕捉して失敗として扱う"
}
*/
int main(int /*argc*/, char** /*argv*/) {
    try {
        test_startpos_node_and_edge_counts();
        test_square_node_id_layout();
        test_rook_on_empty_board_slides_sixteen_squares();
        test_lance_slides_forward_only();
        test_ray_stops_at_own_piece_with_defense();
        test_horse_and_dragon_rays();
        test_pawn_direction_depends_on_color();
        test_hand_edges_only_for_side_with_pieces_in_hand();
        test_attacks_match_core_is_square_attacked();
        test_relation_kind_names();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_yukina_relation_graph_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
