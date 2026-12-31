#include "kadoka/carbon/carbon_analysis.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstdlib>

namespace kadoka::carbon {

namespace {

// 駒が足りない配置の費用（到達しない大きい値）
constexpr int kUnreachable = 1000;
// 由来の中終盤とみなす手数（初期値 #339）
constexpr std::uint32_t kDescendantPly = 60;

// {
//   責務: [Target: 型の1升（升と駒の種類）を保持する]
// }
struct Target {
    int file;
    int rank;
    shogi::PieceType type;
};

// {
//   責務: [sq: 筋と段から升を作る]
// }
shogi::Square sq(int file, int rank) {
    return shogi::Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

// {
//   責務: [distance: 2升の Chebyshev 距離を返す]
// }
int distance(shogi::Square a, shogi::Square b) {
    return std::max(std::abs(a.file - b.file), std::abs(a.rank - b.rank));
}

// {
//   責務: [find_king: 指定側の玉の升を返す（無ければ空）]
// }
std::optional<shogi::Square> find_king(const shogi::Position& position, shogi::Color side) {
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(sq(file, rank));
            if (piece.color == side && piece.type == shogi::PieceType::King) {
                return sq(file, rank);
            }
        }
    }
    return std::nullopt;
}

// {
//   責務: [assign_cost: 型の升へ同じ種類の金銀を重複なく割り当てる最小の手数を全探索で求める（距離は手数の近似 #339）],
//   引数: [position: 局面] [side: 側] [targets: 型] [index: 次の升] [used: 使用済みの升] [hand: 残りの持ち駒（銀, 金）],
//   戻り値: [cost: 最小の手数（不能は kUnreachable）]
// }
int assign_cost(const shogi::Position& position, shogi::Color side, const std::vector<Target>& targets,
                std::size_t index, std::vector<shogi::Square>& used, std::pair<int, int> hand) {
    if (index == targets.size()) {
        return 0;
    }
    const Target& target = targets[index];
    const shogi::Square goal = sq(target.file, target.rank);
    int best = kUnreachable;
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const shogi::Square from = sq(file, rank);
            const auto& piece = position.at(from);
            if (piece.color != side || piece.type != target.type ||
                std::find(used.begin(), used.end(), from) != used.end()) {
                continue;
            }
            used.push_back(from);
            const int rest = assign_cost(position, side, targets, index + 1, used, hand);
            used.pop_back();
            best = std::min(best, rest + distance(from, goal));
        }
    }
    int& stock = target.type == shogi::PieceType::Silver ? hand.first : hand.second;
    if (stock > 0 && position.at(goal).empty()) {
        --stock;
        best = std::min(best, 1 + assign_cost(position, side, targets, index + 1, used, hand));
    }
    return best;
}

// {
//   責務: [cost_of: 型の完成までの手数を返す（持ち駒を含む。不能は -1）]
// }
int cost_of(const shogi::Position& position, shogi::Color side, const std::vector<Target>& targets) {
    std::vector<shogi::Square> used;
    const std::pair<int, int> hand{position.hand_count(side, shogi::PieceType::Silver),
                                   position.hand_count(side, shogi::PieceType::Gold)};
    const int cost = assign_cost(position, side, targets, 0, used, hand);
    return cost >= kUnreachable ? -1 : cost;
}

// {
//   責務: [with_turn: 指定側が手番の局面を SFEN の手番欄の書き換えで作る]
// }
shogi::Position with_turn(const shogi::Position& position, shogi::Color side) {
    if (position.side_to_move() == side) {
        return position;
    }
    std::string sfen = position.to_sfen();
    sfen[sfen.find(' ') + 1] = side == shogi::Color::Black ? 'b' : 'w';
    return shogi::Position::from_sfen(sfen);
}

// {
//   責務: [has_heavy_hand: 相手の持ち駒があるか（打ち込みの脅威）を返す]
// }
bool has_hand(const shogi::Position& position, shogi::Color side) {
    for (const auto type : {shogi::PieceType::Silver, shogi::PieceType::Gold, shogi::PieceType::Bishop,
                            shogi::PieceType::Rook, shogi::PieceType::Knight, shogi::PieceType::Lance}) {
        if (position.hand_count(side, type) > 0) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [attacker_distance: 歩と玉を除く相手の駒が玉の周りへ届くまでの推定手数を返す（持ち駒があれば2以下）]
// }
int attacker_distance(const shogi::Position& position, shogi::Color side) {
    const auto king = find_king(position, side);
    if (!king) {
        return 0;
    }
    int best = has_hand(position, shogi::opposite(side)) ? 2 : 8;
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(sq(file, rank));
            if (!piece.empty() && piece.color != side && piece.type != shogi::PieceType::Pawn &&
                piece.type != shogi::PieceType::King) {
                best = std::min(best, distance(sq(file, rank), *king) - 1);
            }
        }
    }
    return std::max(0, best);
}

// {
//   責務: [square_json: 升を [筋,段] の JSON 配列にする]
// }
std::string square_json(shogi::Square square) {
    return "[" + std::to_string(square.file) + "," + std::to_string(square.rank) + "]";
}

} // namespace

std::vector<TemplateMatch> territory_templates(const shogi::Position& position, shogi::Color side) {
    using T = shogi::PieceType;
    const std::vector<std::pair<const char*, std::vector<Target>>> shapes{
        {"diamond", {{3, 8, T::Silver}, {4, 7, T::Silver}, {4, 9, T::Gold}, {5, 8, T::Gold}}},
        {"hon_mino", {{3, 8, T::Silver}, {4, 9, T::Gold}, {5, 8, T::Gold}}},
        {"mirrored_diamond", {{7, 8, T::Silver}, {6, 7, T::Silver}, {6, 9, T::Gold}, {5, 8, T::Gold}}},
    };
    std::vector<TemplateMatch> out;
    for (const auto& [name, base] : shapes) {
        std::vector<Target> targets = base;
        TemplateMatch match;
        match.name = name;
        match.total = static_cast<int>(targets.size());
        for (auto& target : targets) {
            if (side == shogi::Color::White) {
                target.file = 10 - target.file;
                target.rank = 10 - target.rank;
            }
            const auto& piece = position.at(sq(target.file, target.rank));
            if (piece.color == side && piece.type == target.type) {
                ++match.matched;
            }
        }
        match.distance = cost_of(position, side, targets);
        out.push_back(match);
    }
    return out;
}

std::vector<TacticalBond> tactical_bonds(const shogi::Position& position, shogi::Color side, const BondGraph& graph) {
    std::vector<TacticalBond> bonds;
    if (!graph.king_present) {
        return bonds;
    }
    for (std::size_t i = 1; i < graph.nodes.size(); ++i) {
        if (shogi::is_square_attacked(position, graph.nodes[i].square, side)) {
            bonds.push_back({BondKind::Recapture, graph.nodes[i].square});
        }
    }
    const shogi::Square king = graph.nodes.front().square;
    const bool can_drop = position.hand_count(side, shogi::PieceType::Silver) > 0 ||
                          position.hand_count(side, shogi::PieceType::Gold) > 0;
    for (int file = std::max(1, king.file - 1); file <= std::min(9, king.file + 1); ++file) {
        for (int rank = std::max(1, king.rank - 1); rank <= std::min(9, king.rank + 1); ++rank) {
            const shogi::Square square = sq(file, rank);
            if (!position.at(square).empty()) {
                continue;
            }
            if (!shogi::is_square_attacked(position, square, shogi::opposite(side))) {
                bonds.push_back({BondKind::Escape, square});
            }
            if (can_drop) {
                bonds.push_back({BondKind::Reinforcement, square});
            }
        }
    }
    return bonds;
}

std::vector<RebuildPlan> plan_recrystallization(const shogi::Position& position, shogi::Color side) {
    using T = shogi::PieceType;
    std::vector<RebuildPlan> plans;
    const auto king = find_king(position, side);
    if (!king) {
        return plans;
    }
    // {筋の差, 前進の段数, 駒の種類}。先手の向きで書き、後手は反転する
    const std::vector<std::pair<const char*, std::vector<Target>>> shapes{
        {"smaller_cluster", {{-1, 0, T::Gold}, {0, 1, T::Gold}}},
        {"alternate_mino", {{-1, 0, T::Silver}, {-2, -1, T::Gold}, {-3, 0, T::Gold}}},
        {"emergency_shelter", {{0, 1, T::Gold}, {-1, 1, T::Silver}}},
        {"upper_structure", {{0, 1, T::Silver}, {1, 1, T::Silver}, {-1, 1, T::Gold}, {0, 2, T::Gold}}},
    };
    const int sign = side == shogi::Color::Black ? 1 : -1;
    for (const auto& [name, shape] : shapes) {
        RebuildPlan plan;
        plan.name = name;
        std::vector<Target> targets;
        for (const auto& offset : shape) {
            const int file = king->file + sign * offset.file;
            const int rank = king->rank - sign * offset.rank;
            if (file >= 1 && file <= 9 && rank >= 1 && rank <= 9) {
                targets.push_back({file, rank, offset.type});
                plan.targets.push_back(sq(file, rank));
            }
        }
        const int cost = targets.size() == shape.size() ? cost_of(position, side, targets) : -1;
        plan.feasible = cost >= 0;
        plan.cost = std::max(0, cost);
        std::vector<shogi::Square> nodes = plan.targets;
        nodes.push_back(*king);
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            for (std::size_t j = i + 1; j < nodes.size(); ++j) {
                plan.survival_value += distance(nodes[i], nodes[j]) == 1 ? 1 : 0;
            }
        }
        plans.push_back(plan);
    }
    return plans;
}

FractureScan scan_fracture(const shogi::Position& position, shogi::Color side) {
    FractureScan scan;
    const BondGraph now = build_bond_graph(position, side);
    if (!now.king_present) {
        scan.stage = FractureStage::Collapse;
        return scan;
    }
    for (std::size_t i = 1; i < now.nodes.size(); ++i) {
        const auto& node = now.nodes[i];
        scan.heat.emplace_back(node.square,
                               (node.degree == 0 ? 2 : 0) + (node.attacked ? 1 : 0) + (node.degree <= 1 ? 1 : 0));
    }
    const shogi::Position turned = with_turn(position, shogi::opposite(side));
    for (const auto& move : shogi::generate_legal_moves(turned)) {
        FractureStage stage = FractureStage::Intact;
        int cut = 0;
        const auto& victim = turned.at(move.to);
        if (!victim.empty() && victim.type == shogi::PieceType::King) {
            stage = FractureStage::Collapse;
        } else {
            const BondGraph after = build_bond_graph(turned.after_move(move), side);
            cut = std::max(0, now.edge_count - after.edge_count);
            if (after.king_attacked && after.fracture_risk > 0.0) {
                stage = FractureStage::KingExposure;
            } else if (cut > 0) {
                stage = FractureStage::BondCut;
            } else if (after.local_overload > now.local_overload) {
                stage = FractureStage::Overload;
            } else if (after.attacked_defenders > now.attacked_defenders) {
                stage = FractureStage::FirstDefect;
            }
        }
        if (stage > scan.stage || (stage == scan.stage && cut > scan.bonds_cut)) {
            scan.stage = stage;
            scan.bonds_cut = cut;
            scan.move = move;
        }
    }
    return scan;
}

int attack_resources(const shogi::Position& position, shogi::Color side) {
    int total = position.hand_count(side, shogi::PieceType::Silver) + position.hand_count(side, shogi::PieceType::Gold);
    const auto king = find_king(position, side);
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(sq(file, rank));
            if (piece.color == side &&
                (piece.type == shogi::PieceType::Silver || piece.type == shogi::PieceType::Gold) &&
                (!king || distance(sq(file, rank), *king) > 2)) {
                ++total;
            }
        }
    }
    return total;
}

TimingAdvice advise_timing(const shogi::Position& position, shogi::Color side, int bond_moves_used) {
    TimingAdvice advice;
    const DiamondTerritory territory = compute_diamond_territory(position, side);
    const BondGraph graph = build_bond_graph(position, side);
    advice.completion_distance = territory_templates(position, side).front().distance;
    advice.attack_distance = attacker_distance(position, side);
    if (territory.complete && graph.fracture_risk <= 0.0) {
        advice.decision = TimingDecision::Completed;
    } else if (advice.completion_distance < 0 || !fortify_allowed(territory, graph, bond_moves_used)) {
        advice.decision = TimingDecision::Abort;
    } else if (!graph.king_attacked && advice.completion_distance <= advice.attack_distance) {
        advice.decision = TimingDecision::Continue;
    } else {
        advice.decision = TimingDecision::Pause;
    }
    return advice;
}

bool is_sublimation_move(const shogi::Position& position, const shogi::Move& move) {
    if (!move.from) {
        return false;
    }
    const shogi::Color side = position.side_to_move();
    const auto enemy = find_king(position, shogi::opposite(side));
    const BondGraph graph = build_bond_graph(position, side);
    if (!enemy || !should_release_defender(graph)) {
        return false;
    }
    const bool defender = std::any_of(graph.nodes.begin() + 1, graph.nodes.end(),
                                      [&move](const BondNode& node) { return node.square == *move.from; });
    return defender && distance(move.to, *enemy) <= 2;
}

std::vector<std::string> classify_buckets(const shogi::Position& position, shogi::Color side) {
    std::vector<std::string> out;
    const DiamondTerritory territory = compute_diamond_territory(position, side);
    const BondGraph graph = build_bond_graph(position, side);
    const auto templates = territory_templates(position, side);
    if (templates[1].matched == templates[1].total) {
        out.emplace_back("MINO_BASE");
    }
    if (territory.complete) {
        out.emplace_back("COMPLETE_DIAMOND");
    } else if (territory.matched == 3) {
        out.emplace_back("PARTIAL_DIAMOND");
    } else if (territory.matched == 2) {
        out.emplace_back("BONDING");
    }
    const auto king = find_king(position, side);
    if (king && (graph.king_attacked || graph.attacked_defenders > 0)) {
        if (king->file <= 2 || king->file >= 8) {
            out.emplace_back("EDGE_ATTACK");
        }
        const int front = king->rank + (side == shogi::Color::Black ? -1 : 1);
        if (front >= 1 && front <= 9 &&
            shogi::is_square_attacked(position, sq(king->file, front), shogi::opposite(side))) {
            out.emplace_back("FRONT_ATTACK");
        }
        if (!territory.complete && position.ply() < kDescendantPly) {
            out.emplace_back("FAST_ATTACK");
        }
    }
    if (territory.matched >= 2 && graph.fracture_risk > 0.0) {
        out.emplace_back("DEFECT");
    }
    if (out.empty()) {
        out.emplace_back("OUTSIDE_CONTROL");
    }
    return out;
}

CarbonState CarbonTracker::observe(const shogi::Position& position) {
    const DiamondTerritory territory = compute_diamond_territory(position, side_);
    const BondGraph graph = build_bond_graph(position, side_);
    const int defenders = graph.king_present ? static_cast<int>(graph.nodes.size()) - 1 : 0;
    flags_ = CarbonFlags{};
    if (previous_matched_ >= 0) {
        const bool pressured = graph.king_attacked || graph.attacked_defenders > 0;
        if (territory.matched > previous_matched_) {
            ++bond_moves_;
        }
        if (previous_matched_ >= 2 && defenders < previous_defenders_ && pressured) {
            flags_.fractured = true;
            broken_ = true;
        } else if (broken_ && defenders > previous_defenders_) {
            flags_.rebuilding = true;
        } else if (previous_matched_ >= 3 && territory.matched < previous_matched_ && !pressured) {
            flags_.releasing = true;
        }
    }
    ever_complete_ = ever_complete_ || territory.complete;
    flags_.descendant = ever_complete_ && !territory.complete && position.ply() >= kDescendantPly;
    previous_matched_ = territory.matched;
    previous_defenders_ = defenders;
    states_.push_back(classify_carbon_state(territory, graph, flags_));
    return states_.back();
}

std::string carbon_detail_json(const shogi::Position& position, shogi::Color side, int bond_moves_used) {
    const DiamondTerritory territory = compute_diamond_territory(position, side);
    const BondGraph graph = build_bond_graph(position, side);
    const TimingAdvice timing = advise_timing(position, side, bond_moves_used);
    std::string json = "{\"state\":\"" + state_name(classify_carbon_state(territory, graph, {})) +
                       "\",\"diamond_affinity\":" + std::to_string(territory.affinity) +
                       ",\"bond_density\":" + std::to_string(graph.bond_density) +
                       ",\"fracture_risk\":" + std::to_string(graph.fracture_risk) +
                       ",\"attack_resources\":" + std::to_string(attack_resources(position, side)) +
                       ",\"completion_distance\":" + std::to_string(timing.completion_distance) +
                       ",\"attack_distance\":" + std::to_string(timing.attack_distance) + ",\"nodes\":[";
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        json += (i ? "," : "") + square_json(graph.nodes[i].square);
    }
    json += "],\"edges\":[";
    bool first = true;
    for (std::size_t i = 0; i < graph.adjacency.size(); ++i) {
        for (const std::size_t j : graph.adjacency[i]) {
            if (i < j) {
                json += std::string(first ? "" : ",") + "[" + std::to_string(i) + "," + std::to_string(j) + "]";
                first = false;
            }
        }
    }
    json += "],\"heat\":[";
    const FractureScan scan = scan_fracture(position, side);
    for (std::size_t i = 0; i < scan.heat.size(); ++i) {
        json += std::string(i ? "," : "") + "{\"square\":" + square_json(scan.heat[i].first) +
                ",\"value\":" + std::to_string(scan.heat[i].second) + "}";
    }
    json += "],\"rebuild\":[";
    const auto plans = plan_recrystallization(position, side);
    for (std::size_t i = 0; i < plans.size(); ++i) {
        json += std::string(i ? "," : "") + "{\"name\":\"" + plans[i].name +
                "\",\"feasible\":" + (plans[i].feasible ? "true" : "false") +
                ",\"cost\":" + std::to_string(plans[i].cost) + "}";
    }
    return json + "]}";
}

} // namespace kadoka::carbon
