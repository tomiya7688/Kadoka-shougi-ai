#include "kadoka/rin_graph/graph_builder.hpp"

#include "kadoka/movegen.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::rin {

namespace {

/* { "補足": "持駒バケットの並び。Core の Hands の並び（歩・香・桂・銀・金・角・飛）と一致させる。" } */
constexpr std::array<PieceType, kHandTypeCount> kHandTypes{
    PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
    PieceType::Gold, PieceType::Bishop, PieceType::Rook,
};

/* {
  "責務": { "color_index": "手番の色を持駒バケットの列の半分の位置に変換する" },
  "処理": ["先手は0、後手は1を返す"],
  "引数": { "color": "対象の色" },
  "戻り値": { "index": "0または1" }
}
*/
std::size_t color_index(Color color) {
    return color == Color::Black ? 0U : 1U;
}

/* {
  "責務": { "hand_bucket_offset": "持駒バケットの先頭ノードの添字を求める" },
  "処理": ["ノード数から末尾の持駒バケット数を引く"],
  "引数": { "graph": "対象のグラフ" },
  "戻り値": { "offset": "先頭の持駒バケットの添字" },
  "エラー": { "std::invalid_argument": "ノード数が持駒バケット数より少ない時" }
}
*/
std::size_t hand_bucket_offset(const PositionGraph& graph) {
    if (graph.nodes.size() < kSquareNodeCount + kHandBucketCount) {
        throw std::invalid_argument("graph has no hand bucket nodes");
    }
    return graph.nodes.size() - kHandBucketCount;
}

} // namespace

/* {
  "責務": { "build_position_graph": "Core の Position から決定的な関係グラフを作る" },
  "処理": [
    "升ノード81個を添字順に作る",
    "盤上の駒を升の添字順にノードとして追加する",
    "先手・後手の持駒バケット14個を末尾に追加する",
    "8近傍の ADJACENT 辺を両向きに作る",
    "駒から升への OCCUPIES 辺を作る",
    "手番側の合法な駒打ちだけを持駒バケットから升への HAND_CAN_DROP 辺にする"
  ],
  "引数": { "position": "グラフの元になる局面（読み取り専用）" },
  "戻り値": { "graph": "同じ局面からは常に同じ順序のノードと辺を持つ PositionGraph" },
  "エラー": { "std::invalid_argument": "持駒にできない駒種が手の中に現れた時（Core の不変条件違反）" },
  "副作用": { "局面": "変更しない" },
  "補足": ["合法手は generate_legal_moves の結果だけを使い、規則を再実装しない"]
}
*/
PositionGraph build_position_graph(const Position& position) {
    PositionGraph graph;
    graph.side_to_move = position.side_to_move();

    /* { "補足": "升ノードを添字順に作る（rank 優先）。" } */
    for (std::size_t i = 0; i < kSquareNodeCount; ++i) {
        GraphNode node;
        node.type = NodeType::Square;
        node.square = Square{static_cast<std::uint8_t>(i % 9U + 1U), static_cast<std::uint8_t>(i / 9U + 1U)};
        graph.nodes.push_back(node);
    }

    /* { "補足": "盤上の駒を升の添字順に追加する。駒ノードの添字は升ノードの後ろから続く。" } */
    for (std::size_t i = 0; i < kSquareNodeCount; ++i) {
        const Square square{static_cast<std::uint8_t>(i % 9U + 1U), static_cast<std::uint8_t>(i / 9U + 1U)};
        const Piece& piece = position.at(square);
        if (piece.empty())
            continue;
        GraphNode node;
        node.type = NodeType::Piece;
        node.color = piece.color;
        node.piece_type = piece.type;
        node.square = square;
        graph.nodes.push_back(node);
    }

    /* { "補足": "持駒バケットを先手7種・後手7種の順で末尾に追加する。" } */
    for (const Color color : {Color::Black, Color::White}) {
        for (const PieceType type : kHandTypes) {
            GraphNode node;
            node.type = NodeType::HandBucket;
            node.color = color;
            node.piece_type = type;
            node.count = position.hand_count(color, type);
            graph.nodes.push_back(node);
        }
    }

    /* { "補足": "ADJACENT: 8近傍の升同士を向きごとに辺にする。升ノードは添字順なので辺の順序も固定される。" } */
    for (std::size_t i = 0; i < kSquareNodeCount; ++i) {
        const int file = static_cast<int>(i % 9U);
        const int rank = static_cast<int>(i / 9U);
        for (int df = -1; df <= 1; ++df) {
            for (int dr = -1; dr <= 1; ++dr) {
                if (df == 0 && dr == 0)
                    continue;
                const int nf = file + df;
                const int nr = rank + dr;
                if (nf < 0 || nf > 8 || nr < 0 || nr > 8)
                    continue;
                graph.edges.push_back(GraphEdge{EdgeType::Adjacent, static_cast<std::uint32_t>(i),
                                                static_cast<std::uint32_t>(nr * 9 + nf)});
            }
        }
    }

    /* { "補足": "OCCUPIES: 駒ノードから、その駒がいる升ノードへの辺にする。" } */
    for (std::size_t node_index = kSquareNodeCount; node_index < graph.nodes.size(); ++node_index) {
        const GraphNode& node = graph.nodes[node_index];
        if (node.type != NodeType::Piece)
            continue;
        graph.edges.push_back(GraphEdge{EdgeType::Occupies, static_cast<std::uint32_t>(node_index),
                                        static_cast<std::uint32_t>(square_node_index(*node.square))});
    }

    /* { "補足": "HAND_CAN_DROP: 手番側の合法な駒打ちだけを (駒種, 升) の固定順で辺にする。" } */
    /* { "補足": "同じ組の駒打ちが複数ある場合（成りの有無など）も辺は1本にまとめる。" } */
    std::array<bool, kHandTypeCount * kSquareNodeCount> can_drop{};
    for (const Move& move : generate_legal_moves(position)) {
        if (!move.is_drop())
            continue;
        const std::size_t type_index = hand_type_index(move.drop_piece);
        can_drop[type_index * kSquareNodeCount + square_node_index(move.to)] = true;
    }
    const auto mover_source =
        static_cast<std::uint32_t>(hand_bucket_offset(graph) + color_index(position.side_to_move()) * kHandTypeCount);
    for (std::size_t type_index = 0; type_index < kHandTypeCount; ++type_index) {
        for (std::size_t square_index = 0; square_index < kSquareNodeCount; ++square_index) {
            if (!can_drop[type_index * kSquareNodeCount + square_index])
                continue;
            graph.edges.push_back(GraphEdge{EdgeType::HandCanDrop,
                                            static_cast<std::uint32_t>(mover_source + type_index),
                                            static_cast<std::uint32_t>(square_index)});
        }
    }

    return graph;
}

/* {
  "責務": { "hand_type_index": "持駒にできる駒種を持駒バケットの列番号に変換する" },
  "処理": ["kHandTypes の中から駒種を探し、見つかった位置を返す"],
  "引数": { "type": "変換する駒種" },
  "戻り値": { "index": "0〜6の列番号" },
  "エラー": { "std::invalid_argument": "駒種が持駒にできない時" }
}
*/
std::size_t hand_type_index(PieceType type) {
    for (std::size_t i = 0; i < kHandTypes.size(); ++i) {
        if (kHandTypes[i] == type)
            return i;
    }
    throw std::invalid_argument("piece type cannot be in hand");
}

/* {
  "責務": { "square_node_index": "升の座標から升ノードの添字を求める" },
  "処理": ["file と rank を 0 始まりに直し、rank 優先で並べた添字を返す"],
  "引数": { "square": "対象の升（1..9 の座標）" },
  "戻り値": { "index": "升ノードの添字（0..80）" },
  "エラー": { "std::out_of_range": "升の座標が盤の外の時" }
}
*/
std::size_t square_node_index(Square square) {
    if (!square.valid())
        throw std::out_of_range("square must be inside the 9x9 board");
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

/* {
  "責務": { "hand_bucket_node_index": "持駒バケットのノード添字を求める" },
  "処理": ["末尾の14個を先手7種・後手7種の順に並べた位置から、所有者と駒種で添字を選ぶ"],
  "引数": {
    "graph": "持駒バケットを含む PositionGraph",
    "color": "持駒の所有者",
    "type": "持駒の駒種（歩〜飛）"
  },
  "戻り値": { "index": "持駒バケットのノード添字" },
  "エラー": {
    "std::invalid_argument": "駒種が持駒にできない時、またはグラフに持駒バケットが無い時"
  }
}
*/
std::size_t hand_bucket_node_index(const PositionGraph& graph, Color color, PieceType type) {
    const std::size_t type_index = hand_type_index(type);
    return hand_bucket_offset(graph) + color_index(color) * kHandTypeCount + type_index;
}

} // namespace kadoka::shogi::rin
