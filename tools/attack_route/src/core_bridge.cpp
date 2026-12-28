#include "kadoka/attack_route/core_bridge.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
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
    require_cost(options.unreachable_cost, "unreachable cost");
    if (options.check_goal_cost)
        require_cost(*options.check_goal_cost, "check goal cost");
    if (options.net_entry_cost)
        require_cost(*options.net_entry_cost, "net entry cost");
    if (const auto& w = options.obstacle_model) {
        for (const double value : {w->capture_base, w->support_weight, w->relocation, w->tempo, w->uncertainty,
                                   w->support_benefit, w->promotion_benefit})
            require_cost(value, "obstacle weight");
    }
    static_cast<void>(obstacle_removal_cost(options.obstacle));
}

/* {"責務": {"route_cost_or_unreachable": "局面の攻撃側の最小工事費を求め、路が無ければ代用費用を返す"}, "処理": ["1: plan_position_route で最小費用の路を求める", "2: 路が無ければ unreachable_cost を返す"], "引数": {"position": "Core の局面", "attacker": "攻撃する側", "options": "費用の設定"}, "戻り値": {"cost": "総工事費または代用費用"}, "副作用": "なし", "エラー": "不正な費用でinvalid_argument"} */
double route_cost_or_unreachable(const shogi::Position& position, shogi::Color attacker, const BridgeOptions& options) {
    const auto route = plan_position_route(position, attacker, options);
    return route ? route->route.total_cost : options.unreachable_cost;
}

/* {"責務": {"net_entry_targets": "詰みの網の入口（玉から2升の環で、空いた逃げ道に隣り合う升）を目標として集める"}, "処理": ["1: 玉の周りで、守り側の駒が無く攻撃側の利きも無い升を空いた逃げ道とする", "2: 玉から2升の環で、自駒でなく、空いた逃げ道に隣り合う升を節点の昇順で NetEntry にする"], "引数": {"position": "Core の局面", "attacker": "攻撃する側", "king": "相手玉の節点", "net_entry_cost": "網の目標の補正費用"}, "戻り値": {"goals": "網の目標の列"}, "副作用": "なし", "エラー": "なし", "補足": ["駒種に依らず盤面だけで決まる条件にして、駒ごとの到達の可否は路の探索に任せる"]} */
std::vector<GoalTarget> net_entry_targets(const shogi::Position& position, const shogi::Color attacker,
                                          const NodeId king, const double net_entry_cost) {
    const auto controlled = control_counts(position, attacker);
    const int king_file = static_cast<int>(king % kBoardFiles);
    const int king_rank = static_cast<int>(king / kBoardFiles);
    std::vector<NodeId> open;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const int df = std::abs(static_cast<int>(node % kBoardFiles) - king_file);
        const int dr = std::abs(static_cast<int>(node / kBoardFiles) - king_rank);
        const shogi::Piece& piece = position.at(square_of_node(node));
        if (std::max(df, dr) == 1 && controlled[node] == 0 && (piece.empty() || piece.color == attacker))
            open.push_back(node);
    }
    std::vector<GoalTarget> goals;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const int file = static_cast<int>(node % kBoardFiles);
        const int rank = static_cast<int>(node / kBoardFiles);
        if (std::max(std::abs(file - king_file), std::abs(rank - king_rank)) != 2)
            continue;
        const shogi::Piece& piece = position.at(square_of_node(node));
        if (!piece.empty() && piece.color == attacker)
            continue;
        const bool adjacent = std::any_of(open.begin(), open.end(), [&](const NodeId escape) {
            return std::abs(static_cast<int>(escape % kBoardFiles) - file) <= 1 &&
                   std::abs(static_cast<int>(escape / kBoardFiles) - rank) <= 1;
        });
        if (adjacent)
            goals.push_back({node, GoalKind::NetEntry, net_entry_cost});
    }
    return goals;
}

/* {"責務": {"check_goal_targets": "攻撃側の駒が相手玉へ王手できる升を、王手の目標（費用補正つき）として集める"}, "処理": ["1: 玉を除く攻撃駒ごとに、攻撃側の盤面で攻撃路の graph を作る", "2: 玉の節点へ辺が張れる升（玉の升と自駒の升を除く）を王手の升とし、同じ升は1度だけ数える", "3: 節点の昇順で Check の目標の列にする"], "引数": {"board": "攻撃側から見た盤面", "side": "攻撃する側", "king": "相手玉の節点", "check_goal_cost": "王手の目標の補正費用（非負）", "move_cost": "1手の非負の費用"}, "戻り値": {"goals": "王手の目標の列（無ければ空）"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument", "補足": ["王手の升は、その駒が升から玉へ1手で動ける升とする（駒を打つ禁止・二歩・打ち歩詰めは扱わない）"]} */
std::vector<GoalTarget> check_goal_targets(const CorridorBoard& board, const Side side, const NodeId king,
                                           const double check_goal_cost, const double move_cost) {
    std::array<bool, kSquareCount> is_check{};
    for (const AttackPiece piece : kAllPieces) {
        if (piece == AttackPiece::King)
            continue;
        const AttackGraph graph = build_piece_graph(board, piece, side, move_cost);
        for (NodeId node = 0; node < kSquareCount; ++node) {
            if (node == king || board[node].occupant == Occupant::Own || is_check[node])
                continue;
            for (const EdgeId id : graph.out_edges(node)) {
                if (graph.edge(id).to == king) {
                    is_check[node] = true;
                    break;
                }
            }
        }
    }
    std::vector<GoalTarget> goals;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        if (is_check[node])
            goals.push_back({node, GoalKind::Check, check_goal_cost});
    }
    return goals;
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
    // 王手の目標は補正費用が指定された時だけ作る。
    if (options.check_goal_cost) {
        const auto checks = check_goal_targets(corridor_board_from_position(position, attacker, options),
                                               side_of(attacker), *king, *options.check_goal_cost, options.move_cost);
        goals.insert(goals.end(), checks.begin(), checks.end());
    }
    // 網の入口も補正費用が指定された時だけ作る。
    if (options.net_entry_cost) {
        const auto nets = net_entry_targets(position, attacker, *king, *options.net_entry_cost);
        goals.insert(goals.end(), nets.begin(), nets.end());
    }
    return goals;
}

std::array<int, kSquareCount> control_counts(const shogi::Position& position, const shogi::Color color) {
    // 全ての駒を相手駒にすると、辺は味方の駒の升（守り）まで届いて止まる。
    CorridorBoard board{};
    for (NodeId node = 0; node < kSquareCount; ++node) {
        if (!position.at(square_of_node(node)).empty())
            board[node].occupant = Occupant::Enemy;
    }
    std::array<int, kSquareCount> counts{};
    for (const AttackPiece piece : kAllPieces) {
        std::optional<AttackGraph> graph;
        for (NodeId node = 0; node < kSquareCount; ++node) {
            const shogi::Piece& own = position.at(square_of_node(node));
            if (own.empty() || own.color != color || attack_piece_of(own.type) != piece)
                continue;
            if (!graph)
                graph = build_piece_graph(board, piece, side_of(color), 0.0);
            for (const EdgeId id : graph->out_edges(node))
                ++counts[graph->edge(id).to];
        }
    }
    return counts;
}

Obstacle evaluate_obstacle(const NodeId node, const shogi::PieceType piece, const int support,
                           const double attacker_value, const ObstacleWeights& weights) {
    Obstacle obstacle;
    obstacle.node = node;
    obstacle.piece = piece;
    obstacle.support_strength = static_cast<double>(support);
    obstacle.capture_cost = weights.capture_base;
    if (support > 0)
        obstacle.capture_cost +=
            weights.support_weight * obstacle.support_strength + std::max(0.0, attacker_value - material_value(piece));
    obstacle.displacement_cost = obstacle.capture_cost + weights.tempo;
    obstacle.bypass_cost = obstacle.capture_cost;
    obstacle.breakthrough_cost = std::max(weights.capture_base, attacker_value);
    return obstacle;
}

namespace {

/* {"責務": {"value_of_attack_piece": "攻撃駒の価値を返す"}, "引数": {"piece": "攻撃駒"}, "戻り値": {"value": "駒の価値（玉は0）"}, "副作用": "なし", "エラー": "なし"} */
double value_of_attack_piece(const AttackPiece piece) {
    if (piece == AttackPiece::Horse)
        return material_value(shogi::PieceType::Horse);
    if (piece == AttackPiece::Dragon)
        return material_value(shogi::PieceType::Dragon);
    const auto type = drop_type_of(piece);
    return type ? material_value(*type) : 0.0;
}

/* {"責務": {"BoardContext": "駒種に依らない盤面と利きの数をまとめて使い回す"}, "フィールド": {"base": "基本の盤面", "own": "攻撃側の利き", "enemy": "守り側の利き", "movable": "どかせる自駒の升"}} */
struct BoardContext {
    CorridorBoard base{};
    std::array<int, kSquareCount> own{};
    std::array<int, kSquareCount> enemy{};
    std::array<bool, kSquareCount> movable{};
};

/* {"責務": {"board_context": "局面から BoardContext を作る"}, "処理": ["1: 基本の盤面を作る", "2: 重みがあれば利きを数え、玉以外で1手先がある自駒を調べる"], "引数": {"position": "局面", "attacker": "攻撃側", "options": "設定"}, "戻り値": {"context": "作った内容"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
BoardContext board_context(const shogi::Position& position, const shogi::Color attacker, const BridgeOptions& options) {
    BoardContext context;
    context.base = corridor_board_from_position(position, attacker, options);
    if (!options.obstacle_model)
        return context;
    context.own = control_counts(position, attacker);
    context.enemy = control_counts(position, shogi::opposite(attacker));
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const shogi::Piece& piece = position.at(square_of_node(node));
        const auto kind = attack_piece_of(piece.type);
        if (!kind || piece.color != attacker || *kind == AttackPiece::King)
            continue;
        context.movable[node] = !build_piece_graph(context.base, *kind, side_of(attacker), 0.0).out_edges(node).empty();
    }
    return context;
}

/* {"責務": {"price_board": "攻撃駒に応じた工事費を盤面へ上乗せする"}, "処理": ["1: 重みが無ければ基本の盤面を返す", "2: 相手駒は最安案を費用の項へ分ける", "3: 渋滞と減額を置く"], "引数": {"context": "盤面の材料", "position": "局面", "attacker": "攻撃側", "piece": "攻撃駒", "options": "設定"}, "戻り値": {"board": "盤面"}, "副作用": "なし", "エラー": "なし"} */
CorridorBoard price_board(const BoardContext& context, const shogi::Position& position, const shogi::Color attacker,
                          const AttackPiece piece, const BridgeOptions& options) {
    CorridorBoard board = context.base;
    if (!options.obstacle_model)
        return board;
    const ObstacleWeights& w = *options.obstacle_model;
    const double value = value_of_attack_piece(piece);
    const bool promotable = piece == AttackPiece::Rook || piece == AttackPiece::Bishop || piece == AttackPiece::Lance ||
                            piece == AttackPiece::Knight || piece == AttackPiece::Pawn || piece == AttackPiece::Silver;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        CorridorCell& cell = board[node];
        const std::size_t rank = node / kBoardFiles;
        if (cell.occupant == Occupant::Enemy) {
            const Obstacle o =
                evaluate_obstacle(node, position.at(square_of_node(node)).type, context.enemy[node], value, w);
            const double cheapest =
                obstacle_removal_cost({o.capture_cost, o.displacement_cost, o.bypass_cost, o.breakthrough_cost});
            // 突破が取るより安ければ駒損として、そうでなければ取る費用を基本・交換・駒損へ分ける。
            if (o.breakthrough_cost < o.capture_cost) {
                cell.obstacle_removal = 0.0;
                cell.sacrifice_cost = cheapest;
            } else {
                cell.obstacle_removal = w.capture_base;
                cell.exchange_cost = w.support_weight * o.support_strength;
                cell.sacrifice_cost = std::max(0.0, cheapest - w.capture_base - cell.exchange_cost);
            }
            cell.tempo_cost = w.tempo;
            if (context.enemy[node] > 0)
                cell.uncertainty_cost = w.uncertainty;
        } else if (cell.occupant == Occupant::Own && context.movable[node]) {
            cell.relocation_cost = w.relocation;
            cell.tempo_cost = w.tempo;
        }
        // 経路の駒自身の利きは区別できないので、味方の利きが1つでもあれば支援とみなす。
        if (context.own[node] > 0)
            cell.benefit += w.support_benefit;
        const bool camp = attacker == shogi::Color::Black ? rank <= 2 : rank >= 6;
        if (promotable && camp)
            cell.benefit += w.promotion_benefit;
    }
    return board;
}

/* {"責務": {"make_search": "1種類の攻撃駒の探索の材料を作る"}, "処理": ["1: 盤面から graph を作る", "2: 盤上の同種の自駒と打ち込みの供給元を集める"], "引数": {"context": "盤面の材料", "position": "局面", "attacker": "攻撃側", "piece": "攻撃駒", "drop_piece": "持駒", "goals": "目標", "options": "設定"}, "戻り値": {"search": "材料。供給元か目標が無ければ nullopt"}, "副作用": "なし", "エラー": "drop_piece と piece の不一致で invalid_argument"} */
std::optional<PieceSearch> make_search(const BoardContext& context, const shogi::Position& position,
                                       const shogi::Color attacker, const AttackPiece piece,
                                       const std::optional<shogi::PieceType> drop_piece,
                                       const std::vector<GoalTarget>& goals, const BridgeOptions& options) {
    if (drop_piece && attack_piece_of(*drop_piece) != piece)
        throw std::invalid_argument("drop piece does not match the attack piece");
    std::vector<NodeId> sources;
    for (NodeId node = 0; node < kSquareCount; ++node) {
        const shogi::Piece& own = position.at(square_of_node(node));
        if (!own.empty() && own.color == attacker && attack_piece_of(own.type) == piece)
            sources.push_back(node);
    }
    const bool can_drop = drop_piece && position.hand_count(attacker, *drop_piece) > 0;
    if ((sources.empty() && !can_drop) || goals.empty())
        return std::nullopt;
    const CorridorBoard board = price_board(context, position, attacker, piece, options);
    PieceSearch search{piece, drop_piece, build_piece_graph(board, piece, side_of(attacker), options.move_cost),
                       std::move(sources), goals};
    if (can_drop)
        search.sources.push_back(add_drop_source(search.graph, board, options.drop_cost));
    return search;
}

/* {"責務": {"route_of_search": "探索の材料から最小費用の路を求める"}, "処理": ["1: plan_route を呼ぶ", "2: 供給元が打ち込みの節点の時だけ駒種を記録する"], "引数": {"search": "探索の材料"}, "戻り値": {"route": "攻撃路。無ければ nullopt"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
std::optional<PieceRoute> route_of_search(const PieceSearch& search) {
    auto route = plan_route(search.graph, search.sources, search.goals);
    if (!route)
        return std::nullopt;
    std::optional<shogi::PieceType> used_drop;
    if (route->source >= kSquareCount)
        used_drop = search.drop_piece;
    return PieceRoute{search.piece, used_drop, std::move(*route)};
}

} // namespace

CorridorBoard piece_corridor_board(const shogi::Position& position, const shogi::Color attacker,
                                   const AttackPiece piece, const BridgeOptions& options) {
    return price_board(board_context(position, attacker, options), position, attacker, piece, options);
}

std::vector<PieceSearch> position_searches(const shogi::Position& position, const shogi::Color attacker,
                                           const BridgeOptions& options) {
    const std::vector<GoalTarget> goals = king_goal_set(position, attacker, options);
    std::vector<PieceSearch> searches;
    if (goals.empty())
        return searches;
    const BoardContext context = board_context(position, attacker, options);
    // 駒種ごとに、盤上の駒の探索と、持駒があれば打ち込みの探索を並べる（同点は先の候補が残る順）。
    for (const AttackPiece piece : kAllPieces) {
        const std::optional<shogi::PieceType> hand = drop_type_of(piece);
        std::vector<std::optional<shogi::PieceType>> drops{std::nullopt};
        if (hand && position.hand_count(attacker, *hand) > 0)
            drops.push_back(hand);
        for (const auto& drop : drops) {
            auto search = make_search(context, position, attacker, piece, drop, goals, options);
            if (search)
                searches.push_back(std::move(*search));
        }
    }
    return searches;
}

std::optional<PieceRoute> plan_piece_route(const shogi::Position& position, const shogi::Color attacker,
                                           const AttackPiece piece, const std::optional<shogi::PieceType> drop_piece,
                                           const BridgeOptions& options) {
    const std::vector<GoalTarget> goals = king_goal_set(position, attacker, options);
    const auto search =
        make_search(board_context(position, attacker, options), position, attacker, piece, drop_piece, goals, options);
    return search ? route_of_search(*search) : std::nullopt;
}

std::optional<PieceRoute> plan_position_route(const shogi::Position& position, const shogi::Color attacker,
                                              const BridgeOptions& options) {
    std::optional<PieceRoute> best;
    for (const PieceSearch& search : position_searches(position, attacker, options)) {
        auto candidate = route_of_search(search);
        // 厳密に小さい時だけ採用する（同点は先の候補を残す）。
        if (candidate && (!best || candidate->route.total_cost < best->route.total_cost))
            best = std::move(candidate);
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
    const bool own_turn = before.side_to_move() == attacker_;
    const shogi::Position after = before.after_move(move);
    const shogi::Piece& target = before.at(move.to);
    // 攻撃側の手なら、1手ぶんの手数を払い、駒を取った升を覚える。
    if (own_turn) {
        ledger_.pay(CostKind::Move, move_cost_);
        ++tempos_;
    }
    const bool recapture = !own_turn && last_capture_ && *last_capture_ == move.to && !target.empty();
    // 手の前後で攻撃側の駒の価値が減った分を払う。取った直後の取り返しは交換、それ以外は駒損。
    const double loss = material_of(before, attacker_) - material_of(after, attacker_);
    if (loss > 0.0) {
        ledger_.pay(recapture ? CostKind::Exchange : CostKind::Sacrifice, loss);
        if (!own_turn && !target.empty())
            lost_.push_back(target.type);
    }
    if (recapture)
        ++exchanges_;
    last_capture_.reset();
    if (own_turn && !target.empty())
        last_capture_ = move.to;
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
