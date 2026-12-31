#include "kadoka/fumkorogashi/kyumu_board.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/impasse.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <queue>
#include <random>
#include <stdexcept>

namespace kadoka::fumkorogashi {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/* { "責務": "盤内の隣接升を列挙する", "引数": { "center": "中心の升" }, "戻り値": "最大8升" } */
std::vector<Square> neighbors(const Square center) {
    std::vector<Square> result;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            const int file = center.file + df;
            const int rank = center.rank + dr;
            if ((df != 0 || dr != 0) && file >= 1 && file <= 9 && rank >= 1 && rank <= 9) {
                result.push_back(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            }
        }
    }
    return result;
}

/* { "責務": "升の間のチェビシェフ距離を返す", "引数": { "a": "升", "b": "升" }, "戻り値": "距離" } */
int distance(const Square a, const Square b) {
    return std::max(std::abs(a.file - b.file), std::abs(a.rank - b.rank));
}

/* { "責務": "駒の概算価値（歩を1）を返す", "引数": { "type": "駒の種類" }, "戻り値": "価値。玉と空は0" } */
double piece_value(const PieceType type) {
    constexpr std::array<double, 15> values{0, 1, 3, 4, 5, 6, 8, 10, 0, 6, 6, 6, 6, 10, 12};
    return values.at(static_cast<std::size_t>(type));
}

/* { "責務": "盤上の全升を順に処理する", "引数": { "visit": "升を受け取る処理" }, "戻り値": "なし" } */
template <typename Visit> void for_each_square(Visit visit) {
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            visit(Square{file, rank});
        }
    }
}

/* { "責務": "玉の合法な移動先の数を数える", "引数": { "position": "局面", "king": "手番側の玉の升" }, "戻り値": "合法な玉の手の数" } */
int king_move_count(const Position& position, const Square king) {
    int count = 0;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        count += (move.from && *move.from == king) ? 1 : 0;
    }
    return count;
}

/* { "責務": "seed で再現できる順に合法手を並べる", "引数": { "moves": "合法手", "seed": "seed" }, "戻り値": "並べ替えた合法手（処理系に依存しない）" } */
std::vector<Move> shuffled(std::vector<Move> moves, const std::uint32_t seed) {
    std::mt19937 random(seed);
    for (std::size_t i = moves.size(); i > 1; --i) {
        std::swap(moves[i - 1], moves[random() % i]);
    }
    return moves;
}

/* { "責務": "手番側の即詰みの手を探す", "引数": { "position": "局面", "moves": "合法手" }, "戻り値": "詰ます手。無ければ std::nullopt" } */
std::optional<Move> immediate_mate(const Position& position, const std::vector<Move>& moves) {
    for (const Move& move : moves) {
        const Position child = position.after_move(move);
        if (shogi::is_in_check(child, child.side_to_move()) && shogi::generate_legal_moves(child).empty()) {
            return move;
        }
    }
    return std::nullopt;
}

/* { "責務": "王手の連続の詰みを再帰で調べる", "引数": { "position": "攻め方の手番", "plies": "残り手数", "nodes": "残り予算（消費する）" }, "戻り値": "判定" } */
MateVerdict mate_search(const Position& position, const int plies, std::uint64_t& nodes) {
    bool unknown = false;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        if (nodes == 0) {
            return MateVerdict::Unknown;
        }
        --nodes;
        const Position child = position.after_move(move);
        if (!shogi::is_in_check(child, child.side_to_move())) {
            continue;
        }
        const auto replies = shogi::generate_legal_moves(child);
        if (replies.empty()) {
            return MateVerdict::Mate;
        }
        if (plies < 3) {
            continue;
        }
        bool all_mated = true;
        for (const Move& reply : replies) {
            const MateVerdict verdict = mate_search(child.after_move(reply), plies - 2, nodes);
            unknown = unknown || verdict == MateVerdict::Unknown;
            if (verdict != MateVerdict::Mate) {
                all_mated = false;
                break;
            }
        }
        if (all_mated) {
            return MateVerdict::Mate;
        }
    }
    return unknown ? MateVerdict::Unknown : MateVerdict::NoMate;
}

} // namespace

int forward_progress_of(const Square square, const Color color) {
    return color == Color::Black ? 9 - square.rank : square.rank - 1;
}

std::optional<Square> find_king(const Position& position, const Color color) {
    std::optional<Square> king;
    for_each_square([&](const Square square) {
        const Piece piece = position.at(square);
        if (piece.type == PieceType::King && piece.color == color) {
            king = square;
        }
    });
    return king;
}

TerritoryFeatures king_forward_territory(const Position& position, const Color color,
                                         const EmbeddingSimilarity& embedding) {
    TerritoryFeatures result;
    const auto king = find_king(position, color);
    if (!king) {
        return result;
    }
    const Color enemy = shogi::opposite(color);
    result.forward_distance = forward_progress_of(*king, color);
    int front = 0;
    int nearby_enemy = 0;
    for_each_square([&](const Square square) {
        const Piece piece = position.at(square);
        if (piece.empty()) {
            return;
        }
        if (piece.color == color) {
            front = std::max(front, forward_progress_of(square, color));
        } else if (distance(square, *king) <= 2) {
            ++nearby_enemy;
        }
    });
    result.front_line_distance = front - result.forward_distance;

    const auto around = neighbors(*king);
    int occupied = 0;
    int friendly = 0;
    int safe = 0;
    int attacked = 0;
    for (const Square square : around) {
        const Piece piece = position.at(square);
        const bool hit = shogi::is_square_attacked(position, square, enemy);
        occupied += piece.empty() ? 0 : 1;
        friendly += (!piece.empty() && piece.color == color) ? 1 : 0;
        attacked += hit ? 1 : 0;
        safe += (!hit && (piece.empty() || piece.color == enemy)) ? 1 : 0;
        if (!piece.empty() && piece.color == enemy) {
            result.contact = 1.0;
        }
    }
    const double size = static_cast<double>(around.size());
    result.support_capture = occupied / size;
    result.friendly_cover = friendly / size;
    result.escape_volume = safe / size;
    result.mating_net_risk = attacked / size;
    result.enemy_proximity = std::min(1.0, nearby_enemy / 8.0);
    if (position.side_to_move() == color) {
        result.mobility = king_move_count(position, *king) / size;
    } else {
        result.mobility = result.escape_volume;
        result.checking_resources = analyze_checks(position, color).checks;
    }
    int ahead = 0;
    int ahead_safe = 0;
    for (const Square square : around) {
        if (forward_progress_of(square, color) > result.forward_distance) {
            ++ahead;
            ahead_safe += shogi::is_square_attacked(position, square, enemy) ? 0 : 1;
        }
    }
    result.corridor_safety = ahead == 0 ? 0.0 : static_cast<double>(ahead_safe) / ahead;

    // 危険側の特徴は 1 から引いて平均する
    std::vector<double> parts{result.forward_distance / 8.0,
                              std::clamp(1.0 - result.front_line_distance / 8.0, 0.0, 1.0),
                              result.support_capture,
                              result.friendly_cover,
                              1.0 - std::min(1.0, result.checking_resources / 8.0),
                              result.escape_volume,
                              1.0 - result.mating_net_risk,
                              result.mobility,
                              1.0 - result.contact,
                              1.0 - result.enemy_proximity,
                              result.corridor_safety};
    if (embedding) {
        const double similarity = embedding(position, color);
        if (!std::isfinite(similarity) || similarity < 0.0 || similarity > 1.0) {
            throw std::invalid_argument("embedding_similarity は [0, 1] の有限値である必要があります");
        }
        result.embedding_similarity = similarity;
        parts.push_back(similarity);
    }
    double sum = 0.0;
    for (const double part : parts) {
        sum += part;
    }
    result.affinity = sum / static_cast<double>(parts.size());
    return result;
}

KingHistory summarize_history(const std::vector<Position>& history, const Color color) {
    KingHistory result;
    int current = 0;
    int front = 0;
    for (std::size_t i = 0; i < history.size(); ++i) {
        const auto king = find_king(history[i], color);
        if (!king) {
            continue;
        }
        const int progress = forward_progress_of(*king, color);
        result.previous = i == 0 ? progress : current;
        result.retreated = result.retreated || (i > 0 && progress < current);
        result.peak = std::max(result.peak, progress);
        front += progress >= 4 ? 1 : 0;
        if (i + 8 >= history.size() && shogi::is_in_check(history[i], color)) {
            ++result.recent_checks;
        }
        current = progress;
    }
    result.front_duration = history.empty() ? 0.0 : static_cast<double>(front) / history.size();
    return result;
}

DungBeetleState classify_dung_state(const Position& position, const Color color, const KingHistory& history) {
    const auto king = find_king(position, color);
    if (!king) {
        return DungBeetleState::Outside;
    }
    const int progress = forward_progress_of(*king, color);
    const TerritoryFeatures territory = king_forward_territory(position, color);
    const bool in_check = shogi::is_in_check(position, color);
    if (territory.escape_volume == 0.0 && (in_check || progress > 0)) {
        return DungBeetleState::Trapped;
    }
    if (in_check && history.recent_checks >= 2) {
        return DungBeetleState::CheckStorm;
    }
    if (progress < history.previous) {
        return DungBeetleState::Retreating;
    }
    if (history.retreated && progress > history.previous) {
        return DungBeetleState::SecondAdvance;
    }
    if (progress == 0) {
        return history.peak >= 2 ? DungBeetleState::Descendant : DungBeetleState::Nest;
    }
    if (territory.contact > 0.0) {
        return DungBeetleState::Contact;
    }
    if (territory.front_line_distance <= 0) {
        return DungBeetleState::FrontKing;
    }
    return territory.friendly_cover >= 0.25 ? DungBeetleState::EscortedRoll : DungBeetleState::Rolling;
}

KyumuState classify_kyumu_state(const Position& position, const Color color, const KingHistory& history) {
    const auto king = find_king(position, color);
    if (!king) {
        return KyumuState::Descendant;
    }
    const int progress = forward_progress_of(*king, color);
    if (progress >= kEnemyCampProgress) {
        if (shogi::analyze_impasse(position, color).declaration_points >= 20) {
            return KyumuState::DeclarationBuild;
        }
        return evaluate_escort(position, color).escorts >= 2 ? KyumuState::EnemyCampFortress : KyumuState::EnteringKing;
    }
    if (progress < history.previous) {
        return KyumuState::RetreatRetry;
    }
    if (progress == kEnemyCampProgress - 1) {
        return KyumuState::EnemyBorder;
    }
    if (progress >= 3) {
        return KyumuState::KingRoll;
    }
    if (history.peak > 2 && progress < 2) {
        return KyumuState::Descendant;
    }
    int gold = 0;
    int silver = 0;
    int front = 0;
    bool bishop_home = false;
    const Square home{static_cast<std::uint8_t>(color == Color::Black ? 8 : 2),
                      static_cast<std::uint8_t>(color == Color::Black ? 8 : 2)};
    for_each_square([&](const Square square) {
        const Piece piece = position.at(square);
        if (piece.empty() || piece.color != color) {
            return;
        }
        const int at = forward_progress_of(square, color);
        front += at >= 3 ? 1 : 0;
        gold = piece.type == PieceType::Gold ? std::max(gold, at) : gold;
        silver = piece.type == PieceType::Silver ? std::max(silver, at) : silver;
        bishop_home = bishop_home || (piece.type == PieceType::Bishop && square == home);
    });
    if (gold >= 3) {
        return KyumuState::GoldRam;
    }
    if (silver >= 3 && !bishop_home) {
        return KyumuState::BishopSilverDrill;
    }
    if (progress == 2) {
        return KyumuState::ThirdRankKing;
    }
    return front >= 2 ? KyumuState::FrontierClearing : KyumuState::DreamSeed;
}

std::string_view to_string(const DungBeetleState state) {
    constexpr std::array<std::string_view, 11> names{"NEST",           "ROLLING",     "ESCORTED_ROLL", "FRONT_KING",
                                                     "CONTACT",        "CHECK_STORM", "TRAPPED",       "RETREATING",
                                                     "SECOND_ADVANCE", "DESCENDANT",  "OUTSIDE"};
    return names.at(static_cast<std::size_t>(state));
}

ActiveKingFeatures active_king_features(const Position& position, const Color color) {
    ActiveKingFeatures result;
    const auto king = find_king(position, color);
    if (!king) {
        return result;
    }
    const Color enemy = shogi::opposite(color);
    const TerritoryFeatures territory = king_forward_territory(position, color);
    const auto around = neighbors(*king);
    int friends = 0;
    int enemies = 0;
    int held = 0;
    for (const Square square : around) {
        const Piece piece = position.at(square);
        friends += (!piece.empty() && piece.color == color) ? 1 : 0;
        enemies += (!piece.empty() && piece.color == enemy) ? 1 : 0;
        held += piece.empty() ? 1 : 0;
    }
    const double size = static_cast<double>(around.size());
    result.support_value = friends / size;
    result.capture_value = std::min(1.0, enemies / 2.0);
    result.space_gain = territory.forward_distance / 8.0;
    result.opponent_restriction = (held + enemies) / size;
    result.escort_synergy = evaluate_escort(position, color).coverage;
    int material = 0;
    for_each_square([&](const Square square) { material += position.at(square).empty() ? 0 : 1; });
    result.endgame_activation = std::clamp((40 - material) / 20.0, 0.0, 1.0);
    result.check_exposure =
        shogi::is_in_check(position, color) ? 1.0 : std::min(1.0, territory.checking_resources / 8.0);
    result.mate_risk = territory.mating_net_risk;
    result.escape_loss = 1.0 - territory.escape_volume;
    result.tactical_fragility = territory.enemy_proximity;
    return result;
}

Corridor find_forward_corridor(const Position& position, const Color color) {
    Corridor result;
    const auto king = find_king(position, color);
    if (!king) {
        return result;
    }
    const Color enemy = shogi::opposite(color);
    const EscortReport escort = evaluate_escort(position, color);
    const auto index = [](const Square s) { return static_cast<std::size_t>((s.rank - 1) * 9 + s.file - 1); };

    // 辺の行き先の升の成分から CorridorScore を求める
    const auto score_of = [&](const Square from, const Square to) {
        CorridorFeatures features;
        const auto around = neighbors(to);
        int cover = 0;
        int control = 0;
        int exits = 0;
        int threats = 0;
        for (const Square square : around) {
            const Piece piece = position.at(square);
            const bool hit = shogi::is_square_attacked(position, square, enemy);
            cover += (!piece.empty() && piece.color == color && piece.type != PieceType::King) ? 1 : 0;
            control += shogi::is_square_attacked(position, square, color) ? 1 : 0;
            exits += (!hit && (piece.empty() || piece.color == enemy)) ? 1 : 0;
            threats += hit ? 1 : 0;
        }
        const double size = static_cast<double>(around.size());
        features.forward_progress = forward_progress_of(to, color) > forward_progress_of(from, color) ? 1.0 : 0.0;
        features.escort_density = cover / size;
        features.local_control = control / size;
        features.retreat_options = exits / size;
        features.check_probability = threats / size;
        features.mate_probability = exits == 0 ? 1.0 : 0.0;
        features.tactical_cutoff = escort.escorts == 0 ? 0.5 : 0.0;
        return corridor_score(features);
    };
    const auto passable = [&](const Square square) {
        const Piece piece = position.at(square);
        return (piece.empty() || (piece.color == enemy && piece.type != PieceType::King)) &&
               !shogi::is_square_attacked(position, square, enemy);
    };

    for (const Square square : neighbors(*king)) {
        if (passable(square)) {
            const double score = score_of(*king, square);
            result.best_step_score = result.first_steps == 0 ? score : std::max(result.best_step_score, score);
            ++result.first_steps;
        }
    }

    std::array<double, 81> cost{};
    cost.fill(1e9);
    std::array<std::optional<Square>, 81> parent{};
    using Entry = std::pair<double, std::size_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
    cost[index(*king)] = 0.0;
    queue.push({0.0, index(*king)});
    while (!queue.empty()) {
        const auto [spent, at] = queue.top();
        queue.pop();
        if (spent > cost[at]) {
            continue;
        }
        const Square from{static_cast<std::uint8_t>(at % 9 + 1), static_cast<std::uint8_t>(at / 9 + 1)};
        if (forward_progress_of(from, color) >= kEnemyCampProgress) {
            result.reaches_camp = true;
            for (Square step = from; !(step == *king); step = *parent[index(step)]) {
                result.path.push_back(step);
            }
            std::reverse(result.path.begin(), result.path.end());
            break;
        }
        for (const Square to : neighbors(from)) {
            if (!passable(to)) {
                continue;
            }
            const double next = spent + 4.5 - score_of(from, to);
            if (next < cost[index(to)]) {
                cost[index(to)] = next;
                parent[index(to)] = from;
                queue.push({next, index(to)});
            }
        }
    }
    return result;
}

EscortReport evaluate_escort(const Position& position, const Color color) {
    EscortReport result;
    const auto king = find_king(position, color);
    if (!king) {
        return result;
    }
    const Color enemy = shogi::opposite(color);
    // Core の利き判定は駒を区別しないため、護衛に隣接し味方の利きがある升を「守られた升」とする
    std::vector<Square> escorts;
    double value = 0.0;
    for_each_square([&](const Square square) {
        const Piece piece = position.at(square);
        if (!piece.empty() && piece.color == color && piece.type != PieceType::King && distance(square, *king) <= 2) {
            escorts.push_back(square);
            value += distance(square, *king) == 1 ? piece_value(piece.type) : 0.0;
        }
    });
    result.escorts = static_cast<int>(escorts.size());
    const auto around = neighbors(*king);
    int covered = 0;
    int blocked = 0;
    int back = 0;
    int back_open = 0;
    for (const Square square : around) {
        const Piece piece = position.at(square);
        const bool near_escort =
            std::any_of(escorts.begin(), escorts.end(), [&](const Square e) { return distance(e, square) <= 1; });
        covered += (near_escort && shogi::is_square_attacked(position, square, color)) ? 1 : 0;
        blocked += (!piece.empty() && piece.color == color) ? 1 : 0;
        if (forward_progress_of(square, color) < forward_progress_of(*king, color)) {
            ++back;
            back_open += (piece.empty() && !shogi::is_square_attacked(position, square, enemy)) ? 1 : 0;
        }
    }
    int free_squares = 0;
    int total = 0;
    for (const Square escort : escorts) {
        for (const Square square : neighbors(escort)) {
            ++total;
            free_squares += position.at(square).empty() ? 1 : 0;
        }
    }
    const double size = static_cast<double>(around.size());
    result.coverage = covered / size;
    result.congestion = blocked / size;
    result.mobility = total == 0 ? 0.0 : static_cast<double>(free_squares) / total;
    result.sacrifice_value = std::min(1.0, value / 20.0);
    result.retreat_lane = back == 0 ? 0.0 : static_cast<double>(back_open) / back;
    result.score = result.coverage + result.mobility + result.sacrifice_value + result.retreat_lane - result.congestion;
    return result;
}

CheckEconomy analyze_checks(const Position& position, const Color color) {
    CheckEconomy result;
    const auto king = find_king(position, color);
    if (!king || position.side_to_move() == color) {
        return result;
    }
    const int progress = forward_progress_of(*king, color);
    double king_replies = 0.0;
    double lost_progress = 0.0;
    int narrow = 0;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        const Position child = position.after_move(move);
        if (!shogi::is_in_check(child, color)) {
            continue;
        }
        ++result.checks;
        const bool capturable = shogi::is_square_attacked(child, move.to, color);
        const bool defended = shogi::is_square_attacked(child, move.to, shogi::opposite(color));
        result.useful_checks += (!capturable || defended) ? 1 : 0;
        const auto replies = shogi::generate_legal_moves(child);
        narrow += replies.size() <= 1 ? 1 : 0;
        int king_moves = 0;
        int back = 0;
        for (const Move& reply : replies) {
            if (reply.from && *reply.from == *king) {
                ++king_moves;
                back += std::max(0, progress - forward_progress_of(reply.to, color));
            }
        }
        king_replies += replies.empty() ? 1.0 : static_cast<double>(king_moves) / replies.size();
        lost_progress += king_moves == 0 ? 0.0 : static_cast<double>(back) / king_moves;
    }
    if (result.checks > 0) {
        result.tax.expected_forced_king_moves = king_replies / result.checks;
        result.tax.initiative_loss = std::min(1.0, result.checks / 8.0);
        result.tax.route_disruption = lost_progress / result.checks;
        result.tax.mate_escalation_risk = static_cast<double>(narrow) / result.checks;
    }
    return result;
}

MateBudget mate_budget_for(const int king_progress, MateBudget base) {
    if (king_progress >= 3) {
        base.plies += 2;
        base.node_budget *= 4;
    }
    return base;
}

MateVerdict solve_mate(const Position& position, const MateBudget& budget) {
    std::uint64_t nodes = budget.node_budget;
    return mate_search(position, budget.plies, nodes);
}

KingPlan decide_king_plan(const double safety, const double safety_floor, const EscortReport& escort,
                          const KingHistory& history) {
    if (safety < safety_floor) {
        return KingPlan::Retreat;
    }
    if (escort.escorts == 0) {
        return KingPlan::RebuildEscort;
    }
    return history.retreated ? KingPlan::SecondAdvance : KingPlan::Advance;
}

double tactical_safety_of(const Position& position, const Color color) {
    const TerritoryFeatures territory = king_forward_territory(position, color);
    double risk = 0.05 * territory.checking_resources + 0.6 * territory.mating_net_risk;
    risk += territory.escape_volume == 0.0 ? 0.1 : 0.0;
    risk += shogi::is_in_check(position, color) ? 0.3 : 0.0;
    return std::clamp(1.0 - risk, 0.0, 1.0);
}

double adjust_lambda(const double lambda, const double win_rate, const double identity_rate,
                     const double target_win_rate, const double target_identity_rate) {
    if (!std::isfinite(lambda) || lambda < 0.0) {
        throw std::invalid_argument("lambda は 0 以上の有限値である必要があります");
    }
    for (const double rate : {win_rate, identity_rate, target_win_rate, target_identity_rate}) {
        if (!std::isfinite(rate) || rate < 0.0 || rate > 1.0) {
            throw std::invalid_argument("率は [0, 1] の有限値である必要があります");
        }
    }
    double next = lambda;
    if (identity_rate < target_identity_rate) {
        next += 0.1;
    } else if (win_rate < target_win_rate) {
        next -= 0.1;
    }
    return std::clamp(next, 0.0, 4.0);
}

KyumuDecision choose_kyumu_move(const Position& position, const std::vector<Position>& history,
                                const KyumuConfig& config) {
    if (!std::isfinite(config.lambda) || config.lambda < 0.0 || !std::isfinite(config.safety_floor) ||
        config.safety_floor < 0.0 || config.safety_floor > 1.0 || config.search_depth < 1 || config.node_limit < 1 ||
        config.mate.plies < 1) {
        throw std::invalid_argument("KyumuConfig が不正です");
    }
    const Color color = position.side_to_move();
    std::vector<Position> line = history;
    if (line.empty() || line.back().to_sfen() != position.to_sfen()) {
        line.push_back(position);
    }
    const KingHistory past = summarize_history(line, color);
    KyumuDecision decision;
    decision.state = classify_dung_state(position, color, past);
    const double current_safety = tactical_safety_of(position, color);
    decision.plan = decide_king_plan(current_safety, config.safety_floor, evaluate_escort(position, color), past);
    const auto finish = [&](const StopReason reason) {
        decision.reason = reason;
        decision.trace = std::string(kKyumuVersion) + " seed=" + std::to_string(config.seed) +
                         " state=" + std::string(to_string(decision.state)) +
                         " plan=" + std::to_string(static_cast<int>(decision.plan)) +
                         " reason=" + std::to_string(static_cast<int>(reason));
        return decision;
    };
    if (config.cancel != nullptr && config.cancel->load()) {
        return finish(StopReason::Cancelled);
    }
    if (shogi::adjudicate_entering_king_declaration(position, color).verdict ==
        shogi::EnteringKingDeclarationVerdict::Win) {
        return finish(StopReason::DeclareWin);
    }
    const auto moves = shuffled(shogi::generate_legal_moves(position), config.seed);
    if (moves.empty()) {
        return finish(StopReason::NoLegalMove);
    }
    if (const auto mate = immediate_mate(position, moves)) {
        decision.move = mate;
        decision.identity_compliant = true;
        decision.safety = 1.0;
        return finish(StopReason::ImmediateMate);
    }

    const alpha_beta::MaterialEvaluator evaluator;
    const alpha_beta::AlphaBetaSearch search(evaluator);
    alpha_beta::SearchOptions options;
    options.max_depth = config.search_depth;
    options.node_limit = config.node_limit;
    const auto king = find_king(position, color);
    const int progress = king ? forward_progress_of(*king, color) : 0;
    const int allowance = decision.plan == KingPlan::Retreat ? 3 : 1;

    std::vector<IdentityCandidate> candidates;
    for (const Move& move : moves) {
        if (config.cancel != nullptr && config.cancel->load()) {
            return finish(StopReason::Cancelled);
        }
        const Position child = position.after_move(move);
        const auto searched = search.search(child, options);
        IdentityCandidate candidate;
        candidate.win_value = std::tanh(-searched.score / 1000.0);

        const auto next_king = find_king(child, color);
        const int next_progress = next_king ? forward_progress_of(*next_king, color) : 0;
        const MateBudget budget = mate_budget_for(next_progress, config.mate);
        candidate.tactical_safety = tactical_safety_of(child, color);
        if (solve_mate(child, budget) == MateVerdict::Mate) {
            candidate.tactical_safety = 0.0;
            candidate.win_value = -1.0;
        }

        IdentityFeatures identity;
        identity.king_forward_progress = next_progress / 8.0;
        identity.front_king_duration = past.front_duration;
        const double active = std::max(0.0, active_king_value(active_king_features(child, color)));
        identity.active_king_contribution = active / 6.0;
        candidate.identity_score = identity_score(identity);

        candidate.identity_compliant = next_progress >= past.peak - allowance;
        // 玉が前へ出る手は、前進の価値が王手の税を上回るときだけ押す
        if (king && next_progress > progress) {
            const double value = 1.0 + candidate.identity_score + candidate.win_value;
            candidate.identity_compliant =
                candidate.identity_compliant && should_push_forward(value, check_tax(analyze_checks(child, color).tax));
        }
        candidates.push_back(candidate);
    }

    auto chosen = select_identity_candidate(candidates, config.lambda, config.safety_floor);
    const StopReason reason = chosen ? StopReason::Selected : StopReason::IdentityFallback;
    if (!chosen) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < candidates.size(); ++i) {
            const auto key = [&](const std::size_t at) {
                return candidates[at].tactical_safety + candidates[at].win_value;
            };
            best = key(i) > key(best) ? i : best;
        }
        chosen = best;
    }
    decision.move = moves[*chosen];
    decision.identity_compliant = candidates[*chosen].identity_compliant;
    decision.safety = candidates[*chosen].tactical_safety;
    return finish(reason);
}

std::string_view pure_reference_id(const PureReference reference) {
    constexpr std::array<std::string_view, 4> ids{"pure_bougyoku_policy_v1", "pure_active_king_v1",
                                                  "pure_forward_king_corridor_v1",
                                                  "pure_bougyoku_constrained_search_v1"};
    return ids.at(static_cast<std::size_t>(reference));
}

std::optional<Move> choose_pure_move(const PureReference reference, const Position& position,
                                     const std::vector<Position>& history, const std::uint32_t seed) {
    if (reference == PureReference::ConstrainedSearch) {
        KyumuConfig config;
        config.seed = seed;
        return choose_kyumu_move(position, history, config).move;
    }
    const Color color = position.side_to_move();
    const auto moves = shuffled(shogi::generate_legal_moves(position), seed);
    const auto corridor =
        reference == PureReference::ForwardKingCorridor ? find_forward_corridor(position, color) : Corridor{};
    const auto king = find_king(position, color);
    std::optional<Move> best;
    double best_score = 0.0;
    for (const Move& move : moves) {
        const Position child = position.after_move(move);
        const auto next = find_king(child, color);
        double score = 0.0;
        if (reference == PureReference::ActiveKing) {
            score = active_king_value(active_king_features(child, color));
        } else if (next) {
            score = forward_progress_of(*next, color);
        }
        if (!corridor.path.empty() && move.from && king && *move.from == *king && move.to == corridor.path.front()) {
            score += 10.0;
        }
        if (!best || score > best_score) {
            best = move;
            best_score = score;
        }
    }
    return best;
}

} // namespace kadoka::fumkorogashi
