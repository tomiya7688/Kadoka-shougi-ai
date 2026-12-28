#include "kadoka/attack_route/selector.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::attack_route {
namespace {

/* {"責務": {"PositionPlan": "局面の探索の材料と、最小費用の路を保持する"}, "フィールド": {"searches": "探索の材料", "best": "最小費用の路の添字と路", "kept": "直前の路を新しい盤面で評価し直した路と添字"}} */
struct PositionPlan {
    std::vector<PieceSearch> searches;
    std::optional<std::pair<std::size_t, AttackRoute>> best;
    std::optional<std::pair<std::size_t, AttackRoute>> kept;
};

/* {"責務": {"plan_position": "局面の最小費用の路と、直前の路の残りを求める"}, "処理": ["1: 駒種ごとに最小費用の路を求め最小を残す", "2: 直前の路と同じ駒の探索で、進んだ分を除いて refresh_route し、供給元が残る時だけ残す"], "引数": {"position": "局面", "attacker": "攻撃側", "options": "設定", "previous": "直前の路"}, "戻り値": {"plan": "結果"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
PositionPlan plan_position(const shogi::Position& position, const shogi::Color attacker, const BridgeOptions& options,
                           const std::optional<PieceRoute>& previous) {
    PositionPlan plan;
    plan.searches = position_searches(position, attacker, options);
    for (std::size_t i = 0; i < plan.searches.size(); ++i) {
        const PieceSearch& search = plan.searches[i];
        auto route = plan_route(search.graph, search.sources, search.goals);
        if (route && (!plan.best || route->total_cost < plan.best->second.total_cost))
            plan.best = {i, std::move(*route)};
        if (!previous || previous->piece != search.piece ||
            previous->drop_piece.has_value() != search.drop_piece.has_value())
            continue;
        if (previous->drop_piece && previous->drop_piece != search.drop_piece)
            continue;
        // 盤面が変わると目標の並びも変わるので、節点と種類で添字を引き直す。
        AttackRoute old = previous->route;
        // 路の次の升まで駒を進めた場合は、進んだ分を除いた残りを同じ路として扱う。
        if (std::find(search.sources.begin(), search.sources.end(), old.source) == search.sources.end() &&
            old.nodes.size() > 1) {
            old.nodes.erase(old.nodes.begin());
            old.source = old.nodes.front();
        }
        const auto goal = std::find_if(search.goals.begin(), search.goals.end(), [&](const GoalTarget& g) {
            return g.node == old.goal && g.kind == old.goal_kind;
        });
        if (goal == search.goals.end() ||
            std::find(search.sources.begin(), search.sources.end(), old.source) == search.sources.end())
            continue;
        old.goal_index = static_cast<std::size_t>(goal - search.goals.begin());
        auto updated = refresh_route(search.graph, old, search.goals);
        if (updated)
            plan.kept = {i, std::move(*updated)};
    }
    return plan;
}

/* {"責務": {"effective_cost": "切替費用を考えた工事費を返す"}, "処理": ["1: 直前の路が残っていなければ最小費用を返す", "2: 残っていれば、直前の路の費用と最小費用+切替費用の小さい方を返す"], "引数": {"plan": "探索の結果", "config": "設定"}, "戻り値": {"cost": "実効の工事費。路が無ければ unreachable_cost"}, "副作用": "なし", "エラー": "なし", "補足": ["直前の路が無い時は最小費用そのもの"]} */
double effective_cost(const PositionPlan& plan, const SelectorConfig& config) {
    if (!plan.best)
        return config.options.unreachable_cost;
    if (!plan.kept)
        return plan.best->second.total_cost;
    return std::min(plan.kept->second.total_cost, plan.best->second.total_cost + config.route_switch_cost);
}

/* {"責務": {"detail_of": "路に辺ごとの費用・ボトルネック・障害物を付ける"}, "処理": ["1: 辺の費用を写す", "2: ボトルネックを求める", "3: 路の上の相手駒を障害物として評価する"], "引数": {"position": "局面", "search": "探索の材料", "route": "攻撃路", "options": "設定", "support": "守り側の利き"}, "戻り値": {"detail": "路の詳細"}, "副作用": "なし", "エラー": "なし"} */
RouteDetail detail_of(const shogi::Position& position, const PieceSearch& search, const AttackRoute& route,
                      const BridgeOptions& options, const std::array<int, kSquareCount>& support) {
    RouteDetail detail{
        {search.piece, route.source >= kSquareCount ? search.drop_piece : std::nullopt, route}, {}, {}, {}};
    for (const EdgeId edge : route.edges)
        detail.edge_costs.push_back(search.graph.edge(edge).cost);
    detail.bottleneck = find_bottleneck(search.graph, route);
    const auto type = drop_type_of(search.piece);
    for (const NodeId node : route.nodes) {
        if (node >= kSquareCount)
            continue;
        const shogi::Piece& piece = position.at(square_of_node(node));
        if (piece.empty() || piece.color == position.side_to_move())
            continue;
        detail.obstacles.push_back(evaluate_obstacle(node, piece.type, support[node],
                                                     type ? material_value(*type) : 0.0,
                                                     options.obstacle_model.value_or(ObstacleWeights{})));
    }
    return detail;
}

/* {"責務": {"guard_of": "指した駒を取り返される損を0以下の値で返す"}, "処理": ["1: 移動先に相手の利きが無ければ0", "2: 指した駒の価値から取った駒の価値を引き、味方の守りがあれば半分にする"], "引数": {"position": "指す前", "after": "指した後", "move": "手"}, "戻り値": {"guard": "0以下"}, "副作用": "なし", "エラー": "なし"} */
double guard_of(const shogi::Position& position, const shogi::Position& after, const shogi::Move& move) {
    const shogi::Color attacker = position.side_to_move();
    if (!shogi::is_square_attacked(after, move.to, shogi::opposite(attacker)))
        return 0.0;
    const double moved = material_value(after.at(move.to).type);
    const double captured = material_value(position.at(move.to).type);
    const double loss = std::max(0.0, moved - captured);
    // 守りがあれば取り返せるので損を半分と見る（仮値 #377）。
    return -(shogi::is_square_attacked(after, move.to, attacker) ? loss * 0.5 : loss);
}

/* {"責務": {"write_route": "路1本の JSON を書く"}, "処理": ["1: 駒・供給元・節点列・費用の内訳を書く", "2: 辺ごとの費用と、最大の辺を1とする強度を書く", "3: ボトルネックと障害物を書く"], "引数": {"out": "出力先", "detail": "路の詳細"}, "戻り値": "", "副作用": "out へ追記する", "エラー": "なし"} */
void write_route(std::ostringstream& out, const RouteDetail& detail) {
    const AttackRoute& route = detail.route.route;
    const RouteBreakdown& b = route.breakdown;
    out << "{\"piece\":" << static_cast<int>(detail.route.piece) << ",\"source\":" << route.source
        << ",\"goal\":" << route.goal << ",\"goal_kind\":" << static_cast<int>(route.goal_kind) << ",\"nodes\":[";
    for (std::size_t i = 0; i < route.nodes.size(); ++i)
        out << (i ? "," : "") << route.nodes[i];
    out << "],\"total_cost\":" << route.total_cost << ",\"obstacle_cost\":" << b.obstacle_removal
        << ",\"exchange_cost\":" << b.exchange << ",\"sacrifice_cost\":" << b.sacrifice << ",\"tempo_cost\":" << b.tempo
        << ",\"danger_cost\":" << b.danger << ",\"congestion_cost\":" << b.congestion << ",\"edges\":[";
    double peak = 0.0;
    for (const EdgeCost& cost : detail.edge_costs)
        peak = std::max(peak, edge_weight(cost));
    for (std::size_t i = 0; i < detail.edge_costs.size(); ++i) {
        const double weight = edge_weight(detail.edge_costs[i]);
        out << (i ? "," : "") << "{\"cost\":" << weight << ",\"intensity\":" << (peak > 0.0 ? weight / peak : 0.0)
            << "}";
    }
    out << "],\"bottleneck\":";
    if (detail.bottleneck)
        out << "{\"position\":" << detail.bottleneck->position << ",\"cost\":" << detail.bottleneck->local_cost << "}";
    else
        out << "null";
    out << ",\"obstacles\":[";
    for (std::size_t i = 0; i < detail.obstacles.size(); ++i) {
        const Obstacle& o = detail.obstacles[i];
        out << (i ? "," : "") << "{\"node\":" << o.node << ",\"capture_cost\":" << o.capture_cost
            << ",\"support\":" << o.support_strength << "}";
    }
    out << "]}";
}

} // namespace

SelectorConfig default_selector_config() {
    SelectorConfig config;
    config.options.obstacle_model = ObstacleWeights{};
    config.options.check_goal_cost = 0.5; // 仮値 #377
    config.options.net_entry_cost = 2.0;  // 仮値 #377
    return config;
}

AttackRoutePlanner::AttackRoutePlanner(SelectorConfig config) : config_(std::move(config)) {
    for (const double value : {config_.lambda, config_.mu, config_.guard_weight, config_.route_switch_cost}) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("selector weights must be finite and nonnegative");
    }
    if (config_.alternatives == 0)
        throw std::invalid_argument("alternatives must be at least 1");
}

Decision AttackRoutePlanner::decide(const shogi::Position& position, const std::atomic<bool>* cancel) {
    Decision decision;
    DecisionTrace& trace = decision.trace;
    trace.seed = config_.seed;
    trace.attacker = position.side_to_move();
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        decision.stop = StopReason::NoLegalMoves;
        return decision;
    }
    if (cancel && cancel->load()) {
        decision.stop = StopReason::Cancelled;
        return decision;
    }

    const PositionPlan plan = plan_position(position, trace.attacker, config_.options, previous_);
    trace.route_cost_before = effective_cost(plan, config_);
    trace.goals = king_goal_set(position, trace.attacker, config_.options);
    std::optional<PieceRoute> committed;
    if (plan.best) {
        const bool keep =
            plan.kept && plan.kept->second.total_cost <= plan.best->second.total_cost + config_.route_switch_cost;
        const auto& [index, route] = keep ? *plan.kept : *plan.best;
        const auto support = control_counts(position, shogi::opposite(trace.attacker));
        trace.routes.push_back(detail_of(position, plan.searches[index], route, config_.options, support));
        committed = trace.routes.front().route;
        // 工事現場の変更は、使う駒か目標の升が変わった時とする（同じ路を進んだだけなら変更にしない）。
        trace.switched =
            previous_ && (previous_->route.goal != route.goal || previous_->piece != plan.searches[index].piece);
        // 代替路は全ての駒の k 最短路を費用順に並べ、採用中の路を除く。
        std::vector<std::pair<std::size_t, AttackRoute>> others;
        for (std::size_t i = 0; i < plan.searches.size(); ++i) {
            const PieceSearch& search = plan.searches[i];
            for (auto& other : k_shortest_routes(search.graph, search.sources, search.goals, config_.alternatives)) {
                if (i != index || other.nodes != route.nodes)
                    others.emplace_back(i, std::move(other));
            }
        }
        std::stable_sort(others.begin(), others.end(),
                         [](const auto& a, const auto& b) { return a.second.total_cost < b.second.total_cost; });
        for (std::size_t i = 0; i < others.size() && trace.routes.size() < config_.alternatives; ++i)
            trace.routes.push_back(
                detail_of(position, plan.searches[others[i].first], others[i].second, config_.options, support));
    }

    std::vector<std::size_t> ties;
    double best_score = -std::numeric_limits<double>::infinity();
    for (const shogi::Move& move : moves) {
        if ((cancel && cancel->load()) ||
            (config_.max_candidates != 0 && trace.candidates.size() >= config_.max_candidates)) {
            decision.stop = cancel && cancel->load() ? StopReason::Cancelled : StopReason::BudgetExhausted;
            break;
        }
        const shogi::Position after = position.after_move(move);
        const auto terminal = shogi::adjudicate_terminal_position(after);
        CandidateTrace candidate;
        candidate.move = move;
        if (terminal.winner == trace.attacker) {
            candidate.route_gain = trace.route_cost_before;
            candidate.breakthrough = 1.0;
            trace.candidates.push_back(candidate);
            trace.chosen = trace.candidates.size() - 1;
            decision.move = move;
            decision.stop = StopReason::ImmediateMate;
            previous_ = committed;
            return decision;
        }
        candidate.route_cost_after =
            effective_cost(plan_position(after, trace.attacker, config_.options, committed), config_);
        candidate.route_gain = trace.route_cost_before - candidate.route_cost_after;
        bool breaks = shogi::is_in_check(after, shogi::opposite(trace.attacker));
        if (committed && !position.at(move.to).empty()) {
            const auto& nodes = committed->route.nodes;
            breaks = breaks || std::find(nodes.begin(), nodes.end(), node_of_square(move.to)) != nodes.end();
        }
        candidate.breakthrough = breaks ? 1.0 : 0.0;
        candidate.tactical_guard = guard_of(position, after, move);
        candidate.score = config_.lambda * candidate.route_gain + config_.mu * candidate.breakthrough +
                          config_.guard_weight * candidate.tactical_guard;
        if (candidate.score > best_score + 1e-9) {
            best_score = candidate.score;
            ties.clear();
        }
        if (candidate.score >= best_score - 1e-9)
            ties.push_back(trace.candidates.size());
        trace.candidates.push_back(candidate);
    }
    if (!ties.empty()) {
        // 同点は種と手数から決める（同じ入力なら同じ手。種0は生成順で最初の手）。
        trace.chosen =
            ties[static_cast<std::size_t>(config_.seed == 0 ? 0 : (config_.seed + position.ply()) % ties.size())];
        decision.move = trace.candidates[*trace.chosen].move;
    }
    previous_ = committed;
    return decision;
}

std::string build_route_overlay_json(const DecisionTrace& trace, const BloodTaxLedger* ledger) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "{\"version\":\"" << kSelectorVersion << "\",\"attacker\":\""
        << (trace.attacker == shogi::Color::Black ? "black" : "white")
        << "\",\"route_cost\":" << trace.route_cost_before << ",\"switched\":" << (trace.switched ? "true" : "false")
        << ",\"goals\":[";
    for (std::size_t i = 0; i < trace.goals.size(); ++i)
        out << (i ? "," : "") << "{\"node\":" << trace.goals[i].node
            << ",\"kind\":" << static_cast<int>(trace.goals[i].kind) << "}";
    out << "],\"routes\":[";
    for (std::size_t i = 0; i < trace.routes.size(); ++i) {
        out << (i ? "," : "");
        write_route(out, trace.routes[i]);
    }
    out << "],\"candidates\":[";
    for (std::size_t i = 0; i < trace.candidates.size(); ++i) {
        const CandidateTrace& c = trace.candidates[i];
        out << (i ? "," : "") << "{\"move\":\"" << shogi::move_to_usi(c.move)
            << "\",\"route_cost_after\":" << c.route_cost_after << ",\"route_gain\":" << c.route_gain
            << ",\"score\":" << c.score << "}";
    }
    out << "],\"chosen\":";
    if (trace.chosen)
        out << *trace.chosen;
    else
        out << "null";
    out << ",\"paid_blood_tax\":";
    if (ledger) {
        out << "{\"planned\":" << ledger->planned_total() << ",\"paid\":" << ledger->paid_total()
            << ",\"move\":" << ledger->paid(CostKind::Move) << ",\"sacrifice\":" << ledger->paid(CostKind::Sacrifice)
            << ",\"exchange\":" << ledger->paid(CostKind::Exchange) << "}";
    } else {
        out << "null";
    }
    out << "}";
    return out.str();
}

} // namespace kadoka::attack_route
