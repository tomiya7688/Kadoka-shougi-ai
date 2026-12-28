#include "kadoka/attack_route/core_bridge.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace kadoka::attack_route {
namespace {

// 攻撃駒の全種類（盤上・持駒の候補を回す順）。
constexpr std::array<AttackPiece, 10> kAllPieces{
    AttackPiece::Rook,   AttackPiece::Bishop, AttackPiece::Lance, AttackPiece::Knight, AttackPiece::Pawn,
    AttackPiece::Silver, AttackPiece::Gold,   AttackPiece::King,  AttackPiece::Horse,  AttackPiece::Dragon,
};

// 持駒にできる駒種（玉を除く）。material_of の持駒の集計にも使う。
constexpr std::array<shogi::PieceType, 7> kHandTypes{
    shogi::PieceType::Pawn, shogi::PieceType::Lance,  shogi::PieceType::Knight, shogi::PieceType::Silver,
    shogi::PieceType::Gold, shogi::PieceType::Bishop, shogi::PieceType::Rook,
};

/* {"責務": {"require_cost": "費用が有限かつ0以上であることを確かめる"}, "処理": ["1: 有限かつ0以上なら何もしない", "2: それ以外は例外を送出する"], "引数": {"value": "検査する費用", "name": "エラー文に出す名前"}, "戻り値": "", "副作用": "なし", "エラー": "負または非有限でinvalid_argument"} */
void require_cost(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and nonnegative");
}

/* {"責務": {"require_options": "費用の設定の数値を検査する"}, "処理": ["1: 各費用を非負の有限値として検査する", "2: 除去費用は obstacle_removal_cost が検査する"], "引数": {"options": "費用の設定"}, "戻り値": "", "副作用": "なし", "エラー": "負または非有限でinvalid_argument"} */
void require_options(const BridgeOptions& options) {
    require_cost(options.move_cost, "move cost");
    require_cost(options.drop_cost, "drop cost");
    require_cost(options.danger_cost, "danger cost");
    require_cost(options.escape_control_cost, "escape control cost");
    require_cost(options.check_cost, "check cost");
    require_cost(options.unreachable_cost, "unreachable cost");
    static_cast<void>(obstacle_removal_cost(options.obstacle));
}

/* {"責務": {"route_cost_or_unreachable": "局面の攻撃側の最小工事費を求め、路が無ければ代用費用を返す"}, "処理": ["1: plan_position_route で最小費用の路を求める", "2: 路が無ければ unreachable_cost を返す"], "引数": {"position": "Core の局面", "attacker": "攻撃する側", "options": "費用の設定"}, "戻り値": {"cost": "総工事費または代用費用"}, "副作用": "なし", "エラー": "不正な費用でinvalid_argument"} */
double route_cost_or_unreachable(const shogi::Position& position, shogi::Color attacker, const BridgeOptions& options) {
    const auto route = plan_position_route(position, attacker, options);
    return route ? route->route.total_cost : options.unreachable_cost;
}

} // namespace

Side side_of(const shogi::Color color) noexcept {
    return color == shogi::Color::Black ? Side::Sente : Side::Gote;
}

std::optional<AttackPiece> attack_piece_of(const shogi::PieceType type) noexcept {
    switch (type) {
    case shogi::PieceType::Pawn:
        return AttackPiece::Pawn;
    case shogi::PieceType::Lance:
        return AttackPiece::Lance;
    case shogi::PieceType::Knight:
        return AttackPiece::Knight;
    case shogi::PieceType::Silver:
        return AttackPiece::Silver;
    case shogi::PieceType::Gold:
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
        return AttackPiece::Gold;
    case shogi::PieceType::Bishop:
        return AttackPiece::Bishop;
    case shogi::PieceType::Rook:
        return AttackPiece::Rook;
    case shogi::PieceType::King:
        return AttackPiece::King;
    case shogi::PieceType::Horse:
        return AttackPiece::Horse;
    case shogi::PieceType::Dragon:
        return AttackPiece::Dragon;
    case shogi::PieceType::None:
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<shogi::PieceType> drop_type_of(const AttackPiece piece) noexcept {
    switch (piece) {
    case AttackPiece::Pawn:
        return shogi::PieceType::Pawn;
    case AttackPiece::Lance:
        return shogi::PieceType::Lance;
    case AttackPiece::Knight:
        return shogi::PieceType::Knight;
    case AttackPiece::Silver:
        return shogi::PieceType::Silver;
    case AttackPiece::Gold:
        return shogi::PieceType::Gold;
    case AttackPiece::Bishop:
        return shogi::PieceType::Bishop;
    case AttackPiece::Rook:
        return shogi::PieceType::Rook;
    case AttackPiece::King:
    case AttackPiece::Horse:
    case AttackPiece::Dragon:
        return std::nullopt;
    }
    return std::nullopt;
}

double material_value(const shogi::PieceType type) noexcept {
    switch (type) {
    case shogi::PieceType::Pawn:
        return 1.0;
    case shogi::PieceType::Lance:
    case shogi::PieceType::Knight:
        return 3.0;
    case shogi::PieceType::Silver:
        return 5.0;
    case shogi::PieceType::Gold:
    case shogi::PieceType::ProPawn:
    case shogi::PieceType::ProLance:
    case shogi::PieceType::ProKnight:
    case shogi::PieceType::ProSilver:
        return 6.0;
    case shogi::PieceType::Bishop:
        return 8.0;
    case shogi::PieceType::Rook:
        return 10.0;
    case shogi::PieceType::Horse:
        return 10.0;
    case shogi::PieceType::Dragon:
        return 12.0;
    case shogi::PieceType::King:
    case shogi::PieceType::None:
        return 0.0;
    }
    return 0.0;
}

NodeId node_of_square(const shogi::Square square) {
    if (!square.valid())
        throw std::out_of_range("square must be inside the 9x9 board");
    return square_index(static_cast<std::size_t>(square.file) - 1U, static_cast<std::size_t>(square.rank) - 1U);
}

shogi::Square square_of_node(const NodeId node) {
    if (node >= kSquareCount)
        throw std::out_of_range("node must be inside the 9x9 board");
    return shogi::Square{static_cast<std::uint8_t>(node % kBoardFiles + 1U),
                         static_cast<std::uint8_t>(node / kBoardFiles + 1U)};
}

CorridorBoard corridor_board_from_position(const shogi::Position& position, const shogi::Color attacker,
                                           const BridgeOptions& options) {
    require_options(options);
    const double removal = obstacle_removal_cost(options.obstacle);
    const shogi::Color defender = shogi::opposite(attacker);
    CorridorBoard board{};
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const shogi::Square square = square_of_node(node);
        const shogi::Piece& piece = position.at(square);
        CorridorCell& cell = board[node];
        // 空でない升は、攻撃側の駒か相手の駒かで占有を分ける。
        if (!piece.empty())
            cell.occupant = piece.color == attacker ? Occupant::Own : Occupant::Enemy;
        // 相手の利きがある升へ入る危険。
        if (shogi::is_square_attacked(position, square, defender))
            cell.danger_cost = options.danger_cost;
        // 相手駒の升だけに除去費用を置く。
        if (cell.occupant == Occupant::Enemy)
            cell.obstacle_removal = removal;
    }
    return board;
}

std::vector<GoalTarget> king_goal_set(const shogi::Position& position, const shogi::Color attacker,
                                      const BridgeOptions& options) {
    require_options(options);
    std::optional<NodeId> king;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const shogi::Piece& piece = position.at(square_of_node(node));
        if (piece.type == shogi::PieceType::King && piece.color == shogi::opposite(attacker))
            king = node;
    }
    if (!king)
        return {};

    std::vector<GoalTarget> goals{{*king, GoalKind::King, 0.0}};
    const shogi::Square king_square = square_of_node(*king);
    // 玉の周り8方向。盤外と自駒の升は目標にしない。
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0)
                continue;
            const int file = static_cast<int>(king_square.file) - 1 + df;
            const int rank = static_cast<int>(king_square.rank) - 1 + dr;
            if (file < 0 || file >= static_cast<int>(kBoardFiles) || rank < 0 || rank >= static_cast<int>(kBoardRanks))
                continue;
            const NodeId node = square_index(static_cast<std::size_t>(file), static_cast<std::size_t>(rank));
            const shogi::Piece& piece = position.at(square_of_node(node));
            if (!piece.empty() && piece.color == attacker)
                continue;
            goals.push_back({node, GoalKind::EscapeControl, options.escape_control_cost});
        }
    }
    return goals;
}

/* {"責務": {"check_goal_set": "相手玉に王手をかけられる升（Check の目標）を作る。自駒の升と玉の升は含めない"}, "処理": ["1: 相手玉の升を探す。玉が無ければ空を返す", "2: 玉を除く攻撃駒の種類ごとに、盤面の動きで graph を作る", "3: 自駒でない升から玉の升へ届く辺があれば、その升を Check の目標にする（同じ升は1回だけ）"], "引数": {"position": "Core の局面", "attacker": "攻撃する側の色", "options": "費用の設定"}, "戻り値": {"goals": "Check の目標の列（升の添字順）。玉が無ければ空"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument", "補足": ["この版は plan_piece_route へ接続しない（玉の目標と費用が同点になるため、接続の判断は #377 の残課題）"]} */
std::vector<GoalTarget> check_goal_set(const shogi::Position& position, const shogi::Color attacker,
                                       const BridgeOptions& options) {
    require_options(options);
    std::optional<NodeId> king;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const shogi::Piece& piece = position.at(square_of_node(node));
        if (piece.type == shogi::PieceType::King && piece.color == shogi::opposite(attacker))
            king = node;
    }
    if (!king)
        return {};

    const CorridorBoard board = corridor_board_from_position(position, attacker, options);
    std::vector<bool> is_check(kSquareCount, false);
    // 玉は王手の駒にならないので除く。他の攻撃駒は、升から玉の升へ届く辺で王手を判定する。
    for (const AttackPiece piece : kAllPieces) {
        if (piece == AttackPiece::King)
            continue;
        const AttackGraph graph = build_piece_graph(board, piece, side_of(attacker), options.move_cost);
        for (NodeId from = 0; from < kSquareCount; ++from) {
            if (from == *king || is_check[from])
                continue;
            const shogi::Piece& occupant = position.at(square_of_node(from));
            if (!occupant.empty() && occupant.color == attacker)
                continue;
            for (const EdgeId id : graph.out_edges(from)) {
                if (graph.edge(id).to == *king) {
                    is_check[from] = true;
                    break;
                }
            }
        }
    }

    std::vector<GoalTarget> goals;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        if (is_check[node])
            goals.push_back({node, GoalKind::Check, options.check_cost});
    }
    return goals;
}

std::optional<PieceRoute> plan_piece_route(const shogi::Position& position, const shogi::Color attacker,
                                           const AttackPiece piece, const std::optional<shogi::PieceType> drop_piece,
                                           const BridgeOptions& options) {
    require_options(options);
    if (drop_piece && attack_piece_of(*drop_piece) != piece)
        throw std::invalid_argument("drop piece does not match the attack piece");

    const CorridorBoard board = corridor_board_from_position(position, attacker, options);
    AttackGraph graph = build_piece_graph(board, piece, side_of(attacker), options.move_cost);

    // 供給元は、盤上の同種の自駒と、持駒の打ち込み（補助の節点）。
    std::vector<NodeId> sources;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const shogi::Piece& own = position.at(square_of_node(node));
        if (!own.empty() && own.color == attacker && attack_piece_of(own.type) == piece)
            sources.push_back(node);
    }
    if (drop_piece && position.hand_count(attacker, *drop_piece) > 0)
        sources.push_back(add_drop_source(graph, board, options.drop_cost));
    if (sources.empty())
        return std::nullopt;

    const std::vector<GoalTarget> goals = king_goal_set(position, attacker, options);
    if (goals.empty())
        return std::nullopt;

    auto route = plan_route(graph, sources, goals);
    if (!route)
        return std::nullopt;
    // 供給元が盤外の補助節点（打ち込み）の時だけ駒種を記録する。盤上の供給元からの路は nullopt のまま。
    std::optional<shogi::PieceType> used_drop;
    if (route->source >= kSquareCount)
        used_drop = drop_piece;
    return PieceRoute{piece, used_drop, std::move(*route)};
}

std::optional<PieceRoute> plan_position_route(const shogi::Position& position, const shogi::Color attacker,
                                              const BridgeOptions& options) {
    require_options(options);
    std::optional<PieceRoute> best;
    // 攻撃駒の種類ごとに、盤上の駒の路と、持駒があれば打ち込みの路を比べる。
    for (const AttackPiece piece : kAllPieces) {
        const std::optional<shogi::PieceType> hand = drop_type_of(piece);
        std::vector<std::optional<shogi::PieceType>> drops{std::nullopt};
        if (hand && position.hand_count(attacker, *hand) > 0)
            drops.push_back(hand);
        for (const auto& drop : drops) {
            auto candidate = plan_piece_route(position, attacker, piece, drop, options);
            // 厳密に小さい時だけ採用する（同点は先の候補を残す）。
            if (candidate && (!best || candidate->route.total_cost < best->route.total_cost))
                best = std::move(candidate);
        }
    }
    return best;
}

std::optional<shogi::Move> first_legal_step(const shogi::Position& position, const PieceRoute& piece_route) {
    const auto& nodes = piece_route.route.nodes;
    // 辺が無い路（供給元がそのまま目標など）は手にならない。
    if (piece_route.route.edges.empty() || nodes.size() < 2)
        return std::nullopt;
    const NodeId from = nodes[0];
    const NodeId to = nodes[1];
    const shogi::Square to_square = square_of_node(to);
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        if (move.to != to_square)
            continue;
        // 供給元が盤外の節点なら打ち込み、それ以外は盤上の移動。
        if (from >= kSquareCount) {
            if (move.is_drop() && piece_route.drop_piece && move.drop_piece == *piece_route.drop_piece)
                return move;
        } else if (move.from && *move.from == square_of_node(from)) {
            return move;
        }
    }
    return std::nullopt;
}

LegalMoveGainReport evaluate_legal_move_gains(const shogi::Position& position, const BridgeOptions& options) {
    require_options(options);
    const shogi::Color attacker = position.side_to_move();
    LegalMoveGainReport report;
    report.route_cost_before = route_cost_or_unreachable(position, attacker, options);

    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
    std::vector<double> costs_after;
    costs_after.reserve(moves.size());
    for (const shogi::Move& move : moves)
        costs_after.push_back(route_cost_or_unreachable(position.after_move(move), attacker, options));

    const std::vector<RouteGainCandidate> gains = evaluate_route_gains(report.route_cost_before, costs_after);
    report.candidates.reserve(gains.size());
    for (std::size_t i = 0; i < gains.size(); ++i)
        report.candidates.push_back({moves[i], gains[i].route_cost_after, gains[i].route_gain});
    report.best = select_best_route_gain(gains);
    return report;
}

BloodTaxRecorder::BloodTaxRecorder(const shogi::Color attacker, const double move_cost)
    : attacker_(attacker), move_cost_(move_cost) {
    require_cost(move_cost, "move cost");
}

void BloodTaxRecorder::plan(const double planned_cost) {
    ledger_.plan(planned_cost);
}

void BloodTaxRecorder::on_ply(const shogi::Position& before, const shogi::Move& move) {
    // 攻撃側の手なら、1手ぶんの手数を払う。
    if (before.side_to_move() == attacker_)
        ledger_.pay(CostKind::Move, move_cost_);
    // 手の前後で攻撃側の駒の価値が減った分を、駒損（Sacrifice）として払う。
    const shogi::Position after = before.after_move(move);
    const double loss = material_of(before, attacker_) - material_of(after, attacker_);
    if (loss > 0.0)
        ledger_.pay(CostKind::Sacrifice, loss);
}

const BloodTaxLedger& BloodTaxRecorder::ledger() const noexcept {
    return ledger_;
}

double BloodTaxRecorder::material_of(const shogi::Position& position, const shogi::Color color) {
    double total = 0.0;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const shogi::Piece& piece = position.at(square_of_node(node));
        if (!piece.empty() && piece.color == color)
            total += material_value(piece.type);
    }
    // 持駒の価値も攻撃側の資源として数える。
    for (const shogi::PieceType type : kHandTypes)
        total += material_value(type) * static_cast<double>(position.hand_count(color, type));
    return total;
}

} // namespace kadoka::attack_route
