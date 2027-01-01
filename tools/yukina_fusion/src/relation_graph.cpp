#include "kadoka/yukina_fusion/relation_graph.hpp"

#include <array>
#include <optional>
#include <span>
#include <stdexcept>

namespace kadoka::yukina_fusion {

namespace {

using kadoka::shogi::Board;
using kadoka::shogi::Color;
using kadoka::shogi::Piece;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/*
{
  "責務": "駒の動きの1方向を、筋の差と段の差（前進を正とする）で表す",
  "フィールド": {
    "df": "筋の差（盤の向きに依らない）",
    "dr": "段の差（自分の前進方向を正とする）"
  }
}
*/
struct Offset {
    int df;
    int dr;
};

// 歩・桂・銀・金系・玉・馬・龍の一手の方向（Core の attack.cpp の規則と一致させる）
constexpr std::array<Offset, 1> kPawnSteps{{{0, 1}}};
constexpr std::array<Offset, 2> kKnightSteps{{{-1, 2}, {1, 2}}};
constexpr std::array<Offset, 5> kSilverSteps{{{-1, 1}, {0, 1}, {1, 1}, {-1, -1}, {1, -1}}};
constexpr std::array<Offset, 6> kGoldSteps{{{-1, 1}, {0, 1}, {1, 1}, {-1, 0}, {1, 0}, {0, -1}}};
constexpr std::array<Offset, 8> kKingSteps{{{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}}};
constexpr std::array<Offset, 4> kOrthogonal{{{0, 1}, {0, -1}, {1, 0}, {-1, 0}}};
constexpr std::array<Offset, 4> kDiagonal{{{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}};
// 香の飛び筋（前進のみ）
constexpr std::array<Offset, 1> kForwardRay{{{0, 1}}};

/*
{
  "責務": "駒の種類ごとの、一手の利きの方向と飛び筋の方向を束ねる",
  "フィールド": {
    "steps": "一手で届く方向の列",
    "rays": "飛び筋の方向の列（最初の駒で止まる）"
  }
}
*/
struct Movement {
    std::span<const Offset> steps;
    std::span<const Offset> rays;
};

/*
{
  "責務": "駒の種類から、その駒の利きの方向を返す",
  "処理": ["駒の種類ごとの方向の表を返す（成り駒は金の動き）"],
  "引数": { "type": "駒の種類" },
  "戻り値": { "movement": "一手の方向と飛び筋の方向" },
  "副作用": "なし",
  "エラー": "なし（None は空の方向を返す）"
}
*/
Movement movement_of(const PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return {kPawnSteps, {}};
    case PieceType::Lance:
        return {{}, kForwardRay};
    case PieceType::Knight:
        return {kKnightSteps, {}};
    case PieceType::Silver:
        return {kSilverSteps, {}};
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return {kGoldSteps, {}};
    case PieceType::Bishop:
        return {{}, kDiagonal};
    case PieceType::Rook:
        return {{}, kOrthogonal};
    case PieceType::King:
        return {kKingSteps, {}};
    case PieceType::Horse:
        return {kOrthogonal, kDiagonal};
    case PieceType::Dragon:
        return {kDiagonal, kOrthogonal};
    case PieceType::None:
        return {{}, {}};
    }
    return {{}, {}};
}

/*
{
  "責務": "升ID（0から80）を升の座標へ変換する",
  "処理": ["筋は（ID%9）+1、段は（ID/9）+1とする"],
  "引数": { "id": "升ノードのID（0から80）" },
  "戻り値": { "square": "升の座標" },
  "副作用": "なし",
  "エラー": "なし（呼び出し側が0から80の範囲を保証する）"
}
*/
Square square_of(const std::uint32_t id) {
    return Square{static_cast<std::uint8_t>(id % 9 + 1), static_cast<std::uint8_t>(id / 9 + 1)};
}

/*
{
  "責務": "座標が盤内（筋・段が1から9）か判定する",
  "処理": ["筋と段がともに1以上9以下か確かめる"],
  "引数": { "file": "筋", "rank": "段" },
  "戻り値": { "inside": "盤内ならtrue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool on_board(const int file, const int rank) {
    return file >= 1 && file <= 9 && rank >= 1 && rank <= 9;
}

/*
{
  "責務": "駒ノードから1升への利きを1本の辺にする（味方の駒なら守りの辺）",
  "処理": [
    "目標の升が空なら、与えられた種類（Attack か Sliding）の辺を張る",
    "敵の駒なら、同じ種類の辺を張って升を塞ぐ",
    "味方の駒なら、Defense 辺を駒ノードへ張って升を塞ぐ"
  ],
  "引数": {
    "graph": "辺を追加する関係グラフ",
    "board": "判定に使う盤面",
    "piece_node_at": "升IDから駒ノードIDへの対応（駒が無い升は空）",
    "from_node": "利きを出す駒ノードのID",
    "color": "利きを出す駒の所有者",
    "target_id": "利きの届く升のID",
    "square_kind": "空または敵の升へ張る辺の種類（Attack か Sliding）"
  },
  "戻り値": { "blocked": "目標の升に駒があればtrue（飛び筋はここで止まる）" },
  "副作用": "graph の辺の列へ追加する",
  "エラー": "なし"
}
*/
bool reach_square(RelationGraph& graph, const Board& board,
                  const std::array<std::optional<std::uint32_t>, kRelationSquareNodeCount>& piece_node_at,
                  const std::uint32_t from_node, const Color color, const std::uint32_t target_id,
                  const RelationKind square_kind) {
    const Piece& occupant = board[target_id];
    if (occupant.empty()) {
        graph.edges.push_back(RelationEdge{square_kind, from_node, target_id});
        return false;
    }
    if (occupant.color == color) {
        // 味方の駒は守りの関係として、駒ノード同士を結ぶ
        graph.edges.push_back(RelationEdge{RelationKind::Defense, from_node, *piece_node_at[target_id]});
    } else {
        graph.edges.push_back(RelationEdge{square_kind, from_node, target_id});
    }
    return true;
}

} // namespace

/*
{
  "責務": "座標を升ノードのIDへ変換する",
  "処理": ["升が盤内か確かめる", "（段-1）*9+（筋-1）を返す"],
  "引数": { "square": "変換する升（筋・段は1から9）" },
  "戻り値": { "id": "升ノードのID（0から80）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "升が盤外のとき" }
}
*/
std::uint32_t square_node_id(const Square square) {
    if (!square.valid())
        throw std::invalid_argument("square_node_id: square must be inside the 9x9 board");
    return static_cast<std::uint32_t>((square.rank - 1) * 9 + (square.file - 1));
}

/*
{
  "責務": "Core局面から盤面の関係グラフを純粋に構築する（利き・守り・長距離の利き・持駒の打てる升）",
  "処理": [
    "升ノード81個と先手・後手の持駒ノードを固定IDで作る",
    "盤上の駒ごとに駒ノードを作り、その升へ Occupy 辺を張る",
    "駒の種類ごとのステップ利きと飛び筋を、Core と同じ向き規則で辿る",
    "空または敵の升は Attack（ステップ）または Sliding（飛び筋）の辺、味方の駒は Defense の辺にする",
    "飛び筋は最初の駒で止まり、その駒の升を含める",
    "持駒が1枚以上ある色について、空の升へ Hand 辺を張る"
  ],
  "引数": { "position": "関係を求める Core 局面（読み取りのみ）" },
  "戻り値": { "graph": "ノードと辺を含む関係グラフ" },
  "副作用": "なし",
  "エラー": "なし（Core の Position は常に盤内の状態を保つ）",
  "補足": [
    "Hand 辺は打ち歩詰め・二歩・行き所のない駒を考慮しない（合法性の判定は本関数の対象外、#404）",
    "利きは合法性（王手放置など）を考慮しない擬似合法の利きである（#404）"
  ]
}
*/
RelationGraph build_relation_graph(const Position& position) {
    RelationGraph graph;
    const Board& board = position.board();

    // 升ノード81個と持駒ノード2個は固定IDで先に作る
    for (std::uint32_t id = 0; id < kRelationSquareNodeCount; ++id)
        graph.nodes.push_back(GraphNode{NodeKind::Square, id, Color::Black, PieceType::None});
    graph.nodes.push_back(GraphNode{NodeKind::Hand, 0, Color::Black, PieceType::None});
    graph.nodes.push_back(GraphNode{NodeKind::Hand, 0, Color::White, PieceType::None});

    // 盤上の駒ごとに駒ノードを作り、升へ Occupy 辺を張る
    std::array<std::optional<std::uint32_t>, kRelationSquareNodeCount> piece_node_at{};
    for (std::uint32_t id = 0; id < kRelationSquareNodeCount; ++id) {
        const Piece& piece = board[id];
        if (piece.empty())
            continue;
        const auto node = static_cast<std::uint32_t>(graph.nodes.size());
        graph.nodes.push_back(GraphNode{NodeKind::Piece, id, piece.color, piece.type});
        piece_node_at[id] = node;
        graph.edges.push_back(RelationEdge{RelationKind::Occupy, node, id});
    }

    // 利き・守り・飛び筋を、駒ごとに Core と同じ向きの規則で辿る
    for (std::uint32_t from_id = 0; from_id < kRelationSquareNodeCount; ++from_id) {
        const Piece& piece = board[from_id];
        if (piece.empty())
            continue;
        const std::uint32_t from_node = *piece_node_at[from_id];
        const Square from = square_of(from_id);
        // 前進方向は Core と同じく、先手は段が減る向き、後手は段が増える向き
        const int forward = piece.color == Color::Black ? -1 : 1;
        const Movement moves = movement_of(piece.type);

        for (const Offset& step : moves.steps) {
            const int file = static_cast<int>(from.file) + step.df;
            const int rank = static_cast<int>(from.rank) + step.dr * forward;
            if (!on_board(file, rank))
                continue;
            const auto target = static_cast<std::uint32_t>((rank - 1) * 9 + (file - 1));
            reach_square(graph, board, piece_node_at, from_node, piece.color, target, RelationKind::Attack);
        }

        for (const Offset& ray : moves.rays) {
            int file = static_cast<int>(from.file);
            int rank = static_cast<int>(from.rank);
            while (true) {
                file += ray.df;
                rank += ray.dr * forward;
                if (!on_board(file, rank))
                    break;
                const auto target = static_cast<std::uint32_t>((rank - 1) * 9 + (file - 1));
                // 最初の駒で止まり、その升を含める
                if (reach_square(graph, board, piece_node_at, from_node, piece.color, target, RelationKind::Sliding))
                    break;
            }
        }
    }

    // 持駒が1枚以上ある色は、空の升へ打てる候補の辺を張る（#404）
    constexpr std::array<PieceType, 7> kHandTypes{PieceType::Pawn,   PieceType::Lance, PieceType::Knight,
                                                  PieceType::Silver, PieceType::Gold,  PieceType::Bishop,
                                                  PieceType::Rook};
    for (const Color color : {Color::Black, Color::White}) {
        std::uint32_t total = 0;
        for (const PieceType type : kHandTypes)
            total += position.hand_count(color, type);
        if (total == 0)
            continue;
        const std::uint32_t hand_node = color == Color::Black ? kBlackHandNodeId : kWhiteHandNodeId;
        for (std::uint32_t id = 0; id < kRelationSquareNodeCount; ++id) {
            if (board[id].empty())
                graph.edges.push_back(RelationEdge{RelationKind::Hand, hand_node, id});
        }
    }

    return graph;
}

/*
{
  "責務": "グラフ中の指定した種類の辺の数を数える",
  "処理": ["辺の列を走査し、種類が一致する数を返す"],
  "引数": {
    "graph": "数える対象の関係グラフ",
    "kind": "数える辺の種類"
  },
  "戻り値": { "count": "一致した辺の数" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t count_edges(const RelationGraph& graph, const RelationKind kind) noexcept {
    std::size_t count = 0;
    for (const RelationEdge& edge : graph.edges) {
        if (edge.kind == kind)
            ++count;
    }
    return count;
}

/*
{
  "責務": "辺の種類を、ログや telemetry に出す識別名へ変換する",
  "処理": ["種類に対応する英小文字の識別名を返す"],
  "引数": { "kind": "変換する辺の種類" },
  "戻り値": { "name": "occupy・attack・sliding・defense・hand のいずれか" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view relation_kind_name(const RelationKind kind) noexcept {
    switch (kind) {
    case RelationKind::Occupy:
        return "occupy";
    case RelationKind::Attack:
        return "attack";
    case RelationKind::Sliding:
        return "sliding";
    case RelationKind::Defense:
        return "defense";
    case RelationKind::Hand:
        return "hand";
    }
    return "unknown";
}

} // namespace kadoka::yukina_fusion
