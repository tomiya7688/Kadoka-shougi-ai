#include "kadoka/rin_graph/relation_edges.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/rin_graph/graph_builder.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace kadoka::shogi::rin {

namespace {

/* { "補足": "升の並びを build_position_graph と同じ添字（rank 優先）で持つ81マスの盤。" } */
using Grid = std::array<Piece, kSquareNodeCount>;

/* { "補足": "駒ノードが無い升を表す番兵。" } */
constexpr std::uint32_t kNoNode = 0xFFFFFFFFU;

/* {
  "責務": { "square_from_index": "升ノードの添字から升の座標を求める" },
  "処理": ["build_position_graph と同じ規則（rank 優先・1始まり）で座標を作る"],
  "引数": { "index": "升ノードの添字（0..80）" },
  "戻り値": { "square": "対応する升の座標" }
}
*/
Square square_from_index(std::size_t index) {
    return Square{static_cast<std::uint8_t>(index % 9U + 1U), static_cast<std::uint8_t>(index / 9U + 1U)};
}

/* {
  "責務": { "grid_from_position": "局面の全升の駒を添字順の盤に写す" },
  "処理": ["升ごとに Position::at で駒を読む"],
  "引数": { "position": "読み取る局面" },
  "戻り値": { "grid": "升ノードの添字と同じ順の駒の配列" }
}
*/
Grid grid_from_position(const Position& position) {
    Grid grid{};
    for (std::size_t i = 0; i < kSquareNodeCount; ++i)
        grid[i] = position.at(square_from_index(i));
    return grid;
}

/* {
  "責務": { "is_promoted_type": "駒種が成駒かどうかを判定する" },
  "処理": ["成駒の列挙値なら true を返す"],
  "引数": { "type": "判定する駒種" },
  "戻り値": { "promoted": "成駒なら true" }
}
*/
bool is_promoted_type(PieceType type) {
    switch (type) {
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
    case PieceType::Horse:
    case PieceType::Dragon:
        return true;
    default:
        return false;
    }
}

/* {
  "責務": { "sfen_letter": "駒種を SFEN の英字（大文字）に直す" },
  "処理": ["成駒は元の駒の英字を返す（成りの印は呼び出し側で付ける）"],
  "引数": { "type": "変換する駒種" },
  "戻り値": { "letter": "SFEN の英字" },
  "エラー": { "std::invalid_argument": "駒種が空の時" }
}
*/
char sfen_letter(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
    case PieceType::ProPawn:
        return 'P';
    case PieceType::Lance:
    case PieceType::ProLance:
        return 'L';
    case PieceType::Knight:
    case PieceType::ProKnight:
        return 'N';
    case PieceType::Silver:
    case PieceType::ProSilver:
        return 'S';
    case PieceType::Gold:
        return 'G';
    case PieceType::Bishop:
    case PieceType::Horse:
        return 'B';
    case PieceType::Rook:
    case PieceType::Dragon:
        return 'R';
    case PieceType::King:
        return 'K';
    case PieceType::None:
        break;
    }
    throw std::invalid_argument("empty piece has no SFEN letter");
}

/* {
  "責務": { "position_from_grid": "盤と手番から Core の Position を作る" },
  "処理": [
    "盤を SFEN の盤面部に直す（先手は大文字、後手は小文字、成駒は +）",
    "持駒は空、手数は 1 とし、Position::from_sfen で解析する"
  ],
  "引数": {
    "grid": "升ノードの添字順の盤",
    "side": "手番（generate_pseudo_legal_moves で利きを列挙する側）"
  },
  "戻り値": { "position": "盤と手番が grid と side に一致する局面" },
  "エラー": { "std::invalid_argument": "SFEN の解析に失敗した時（盤の内容が不正な時）" },
  "副作用": { "なし": "引数を変更しない" },
  "補足": ["盤の作り直しは Core の局面を変更せず、利きの列挙だけを別の局面で行うために使う"]
}
*/
Position position_from_grid(const Grid& grid, Color side) {
    std::string sfen;
    for (std::size_t rank = 0; rank < 9U; ++rank) {
        if (rank > 0U)
            sfen.push_back('/');
        int empty_count = 0;
        for (std::size_t column = 0; column < 9U; ++column) {
            // SFEN は 9筋から 1筋へ並べるため、添字を逆から読む。
            const std::size_t file = 8U - column;
            const Piece& piece = grid[rank * 9U + file];
            if (piece.empty()) {
                ++empty_count;
                continue;
            }
            if (empty_count > 0) {
                sfen += std::to_string(empty_count);
                empty_count = 0;
            }
            char letter = sfen_letter(piece.type);
            if (piece.color == Color::White)
                letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
            if (is_promoted_type(piece.type))
                sfen.push_back('+');
            sfen.push_back(letter);
        }
        if (empty_count > 0)
            sfen += std::to_string(empty_count);
    }
    sfen += side == Color::Black ? " b - 1" : " w - 1";
    return Position::from_sfen(sfen);
}

/* {
  "責務": { "is_sliding_type": "射線の上を任意の距離へ進む駒種かを判定する" },
  "処理": ["香・角・飛・馬・龍を滑り駒とする（馬と龍の1歩の利きは距離1なので後段で除外される）"],
  "引数": { "type": "判定する駒種" },
  "戻り値": { "sliding": "滑り駒なら true" }
}
*/
bool is_sliding_type(PieceType type) {
    return type == PieceType::Lance || type == PieceType::Bishop || type == PieceType::Rook ||
           type == PieceType::Horse || type == PieceType::Dragon;
}

/* {
  "責務": { "chebyshev_distance": "2つの升の距離（斜めも1と数える）を求める" },
  "処理": ["筋の差と段の差の大きい方を返す"],
  "引数": { "from": "始点の升", "to": "終点の升" },
  "戻り値": { "distance": "升の距離" }
}
*/
int chebyshev_distance(Square from, Square to) {
    const int df = std::abs(static_cast<int>(to.file) - static_cast<int>(from.file));
    const int dr = std::abs(static_cast<int>(to.rank) - static_cast<int>(from.rank));
    return std::max(df, dr);
}

/* {
  "責務": { "direction_key": "始点から終点への向きを 0..8 の番号にする" },
  "処理": ["筋と段の差の符号を 3 進数の2桁にまとめる（同じ向きは同じ番号）"],
  "引数": { "from": "始点の升", "to": "終点の升（始点と異なる）" },
  "戻り値": { "key": "向きの番号（0..8）" }
}
*/
std::size_t direction_key(Square from, Square to) {
    const int df = (static_cast<int>(to.file) > static_cast<int>(from.file)) -
                   (static_cast<int>(to.file) < static_cast<int>(from.file));
    const int dr = (static_cast<int>(to.rank) > static_cast<int>(from.rank)) -
                   (static_cast<int>(to.rank) < static_cast<int>(from.rank));
    return static_cast<std::size_t>((df + 1) * 3 + (dr + 1));
}

/* {
  "責務": { "piece_node_by_square": "升ごとに駒ノードの添字を引けるようにする" },
  "処理": [
    "graph の升の後ろにある駒ノードを、その升の添字へ写す",
    "局面に駒があるのにノードが無い升があれば例外にする"
  ],
  "引数": {
    "grid": "局面の盤",
    "graph": "build_position_graph で作ったグラフ"
  },
  "戻り値": { "nodes": "升の添字 → 駒ノードの添字（駒が無い升は kNoNode）" },
  "エラー": { "std::invalid_argument": "局面の駒に対応する駒ノードが graph に無い時" }
}
*/
std::vector<std::uint32_t> piece_node_by_square(const Grid& grid, const PositionGraph& graph) {
    std::vector<std::uint32_t> nodes(kSquareNodeCount, kNoNode);
    for (std::size_t i = kSquareNodeCount; i < graph.nodes.size(); ++i) {
        const GraphNode& node = graph.nodes[i];
        if (node.type != NodeType::Piece || !node.square.has_value())
            continue;
        nodes[square_node_index(*node.square)] = static_cast<std::uint32_t>(i);
    }
    for (std::size_t i = 0; i < kSquareNodeCount; ++i) {
        if (!grid[i].empty() && nodes[i] == kNoNode)
            throw std::invalid_argument("graph does not match position");
    }
    return nodes;
}

/* {
  "責務": { "append_blocks_ray_edges": "滑り駒1枚の射線を空盤で求め、遮蔽駒の BLOCKS_RAY 辺を足す" },
  "処理": [
    "滑り駒だけを置いた局面で、その駒の利き（空盤の射線）を列挙する",
    "向きごとに距離の順へ並べ、最初に実盤で塞がれた升の先に射線が続く時だけ辺を足す"
  ],
  "引数": {
    "grid": "実盤",
    "piece_nodes": "升 → 駒ノードの添字",
    "slider_index": "滑り駒のいる升の添字",
    "edges": "辺を追加する先"
  },
  "戻り値": { "なし": "edges に追加する" },
  "エラー": { "std::invalid_argument": "局面の作成に失敗した時" },
  "副作用": { "edges": "辺を末尾に追加する" },
  "補足": ["遮蔽駒は味方でも敵でもよい。射線の先が盤の外で終わる時は辺を作らない"]
}
*/
void append_blocks_ray_edges(const Grid& grid, const std::vector<std::uint32_t>& piece_nodes, std::size_t slider_index,
                             std::vector<GraphEdge>& edges) {
    const Piece slider = grid[slider_index];
    const Square slider_square = square_from_index(slider_index);

    Grid alone{};
    alone[slider_index] = slider;
    const Position alone_position = position_from_grid(alone, slider.color);

    std::array<std::vector<std::size_t>, 9> rays;
    for (const Move& move : generate_pseudo_legal_moves(alone_position)) {
        if (move.is_drop())
            continue;
        rays[direction_key(*move.from, move.to)].push_back(square_node_index(move.to));
    }

    for (std::vector<std::size_t>& ray : rays) {
        if (ray.size() < 2U)
            continue;
        std::sort(ray.begin(), ray.end(), [&](std::size_t lhs, std::size_t rhs) {
            return chebyshev_distance(slider_square, square_from_index(lhs)) <
                   chebyshev_distance(slider_square, square_from_index(rhs));
        });
        for (std::size_t k = 0; k + 1 < ray.size(); ++k) {
            if (!grid[ray[k]].empty()) {
                edges.push_back(GraphEdge{EdgeType::BlocksRay, piece_nodes[ray[k]], piece_nodes[slider_index]});
                break;
            }
        }
    }
}

/* {
  "責務": { "append_king_relation_edges": "玉の升と8近傍へ利きを持つ駒から、その玉の駒ノードへ KING_RELATION 辺を作る" },
  "処理": [
    "玉ごとに、玉の升と8近傍の升を玉の圏内とする",
    "圏内の升への ATTACKS、または圏内の駒への DEFENDS を持つ駒（玉自身を除く）を始点にする"
  ],
  "引数": {
    "graph": "駒ノードを持つグラフ",
    "edges": "作成済みの ATTACKS と DEFENDS を含む辺の列（末尾に KING_RELATION を足す）"
  },
  "補足": ["利きは作成済みの辺だけから導くので、規則を再実装しない。攻め方と守り方は駒の色で区別できる"]
}
*/
void append_king_relation_edges(const PositionGraph& graph, std::vector<GraphEdge>& edges) {
    const std::size_t existing = edges.size();
    for (std::size_t king = kSquareNodeCount; king < graph.nodes.size(); ++king) {
        const GraphNode& node = graph.nodes[king];
        if (node.type != NodeType::Piece || node.piece_type != PieceType::King)
            continue;
        for (std::size_t i = 0; i < existing; ++i) {
            const GraphEdge edge = edges[i];
            if ((edge.type != EdgeType::Attacks && edge.type != EdgeType::Defends) || edge.source == king ||
                chebyshev_distance(*node.square, *graph.nodes[edge.target].square) > 1)
                continue;
            edges.push_back(GraphEdge{EdgeType::KingRelation, edge.source, static_cast<std::uint32_t>(king)});
        }
    }
}

} // namespace

/* {
  "責務": { "build_relation_edges": "Core の既存 API だけで ATTACKS・DEFENDS・SLIDING_RAY・BLOCKS_RAY の辺を作る" },
  "処理": [
    "両色について generate_pseudo_legal_moves で利きを列挙し、味方駒以外の升への ATTACKS 辺にする",
    "遠距離（升の距離2以上）の滑り駒の利きを SLIDING_RAY 辺にする",
    "is_square_attacked で味方駒が守られているかを確かめ、守り手を特定して DEFENDS 辺にする",
    "滑り駒ごとに空盤の射線を調べ、最初に当たる駒が射線の先に続くなら BLOCKS_RAY 辺にする",
    "玉の升と8近傍へ利きを持つ駒から玉の駒ノードへ KING_RELATION 辺を作る",
    "辺は種類・始点・終点の順に並べ、同じ辺は1本にまとめる"
  ],
  "引数": {
    "position": "辺の元になる局面（読み取り専用）",
    "graph": "同じ局面から build_position_graph で作ったグラフ"
  },
  "戻り値": { "edges": "決定的な順序の辺の列。始点・終点は graph の添字" },
  "エラー": {
    "std::invalid_argument": "graph に局面の駒に対応する駒ノードが無い時"
  },
  "副作用": { "局面・graph": "変更しない" },
  "補足": [
    "守り手の特定は、味方駒1枚を敵扱いにした盤で利きを列挙して行う（Core に駒単位の利き API を足さないため）",
    "ATTACKS は空升と敵駒の升だけを対象にし、味方駒の升への利きは DEFENDS と SLIDING_RAY で表す"
  ]
}
*/
std::vector<GraphEdge> build_relation_edges(const Position& position, const PositionGraph& graph) {
    const Grid grid = grid_from_position(position);
    const std::vector<std::uint32_t> piece_nodes = piece_node_by_square(grid, graph);
    std::vector<GraphEdge> edges;

    for (const Color color : {Color::Black, Color::White}) {
        // 味方駒以外の升への利き（空升と敵駒の升）と、その遠距離の滑り利きを作る。
        const Position side_position = position_from_grid(grid, color);
        for (const Move& move : generate_pseudo_legal_moves(side_position)) {
            if (move.is_drop())
                continue;
            const Square from = *move.from;
            const std::size_t from_index = square_node_index(from);
            const std::size_t to_index = square_node_index(move.to);
            edges.push_back(
                GraphEdge{EdgeType::Attacks, piece_nodes[from_index], static_cast<std::uint32_t>(to_index)});
            const Piece& attacker = grid[from_index];
            if (is_sliding_type(attacker.type) && chebyshev_distance(from, move.to) >= 2) {
                edges.push_back(
                    GraphEdge{EdgeType::SlidingRay, piece_nodes[from_index], static_cast<std::uint32_t>(to_index)});
            }
        }

        // 味方駒が守られている升について、守り手を1枚ずつ特定する。
        for (std::size_t target = 0; target < kSquareNodeCount; ++target) {
            const Piece defended = grid[target];
            if (defended.empty() || defended.color != color)
                continue;
            if (!is_square_attacked(position, square_from_index(target), color))
                continue;

            // 守られた駒だけを敵扱いにすると、守り手の利きが味方駒の升への手として列挙される。
            Grid as_enemy = grid;
            as_enemy[target].color = opposite(defended.color);
            const Position as_enemy_position = position_from_grid(as_enemy, color);
            for (const Move& move : generate_pseudo_legal_moves(as_enemy_position)) {
                if (move.is_drop() || square_node_index(move.to) != target)
                    continue;
                const Square from = *move.from;
                const std::size_t from_index = square_node_index(from);
                edges.push_back(GraphEdge{EdgeType::Defends, piece_nodes[from_index], piece_nodes[target]});
                const Piece& defender = grid[from_index];
                if (is_sliding_type(defender.type) && chebyshev_distance(from, move.to) >= 2) {
                    edges.push_back(
                        GraphEdge{EdgeType::SlidingRay, piece_nodes[from_index], static_cast<std::uint32_t>(target)});
                }
            }
        }

        // 滑り駒ごとに、遮蔽駒が射線を止めている辺を作る。
        for (std::size_t index = 0; index < kSquareNodeCount; ++index) {
            const Piece& slider = grid[index];
            if (slider.empty() || slider.color != color || !is_sliding_type(slider.type))
                continue;
            append_blocks_ray_edges(grid, piece_nodes, index, edges);
        }
    }

    append_king_relation_edges(graph, edges);

    std::sort(edges.begin(), edges.end(), [](const GraphEdge& lhs, const GraphEdge& rhs) {
        return std::tie(lhs.type, lhs.source, lhs.target) < std::tie(rhs.type, rhs.source, rhs.target);
    });
    edges.erase(std::unique(edges.begin(), edges.end(),
                            [](const GraphEdge& lhs, const GraphEdge& rhs) {
                                return lhs.type == rhs.type && lhs.source == rhs.source && lhs.target == rhs.target;
                            }),
                edges.end());
    return edges;
}

} // namespace kadoka::shogi::rin
