#include "kadoka/attack_route/attack_route.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::attack_route {
namespace {

// 到達できない節点の距離として使う値。
constexpr double kUnreachable = std::numeric_limits<double>::infinity();

// 滑る駒が1方向へ進める最大の升数（盤の辺の長さ - 1）。
constexpr int kMaxSlideSteps = 8;

/* {"責務": {"require_nonnegative_finite": "値が有限かつ0以上であることを確かめる"}, "処理": ["1: 有限かつ0以上なら何もしない", "2: それ以外は例外を送出する"], "引数": {"value": "検査する値", "name": "エラー文に出す名前"}, "戻り値": "", "副作用": "なし", "エラー": "負または非有限ならinvalid_argument"} */
void require_nonnegative_finite(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and non-negative");
}

/* {"責務": {"validate_cost": "工事費の全項が非負かつ有限であることを確かめる"}, "処理": ["1: 費用の各項を順に検査する"], "引数": {"cost": "検査する工事費の内訳"}, "戻り値": "", "副作用": "なし", "エラー": "いずれかの項が負または非有限ならinvalid_argument"} */
void validate_cost(const EdgeCost& cost) {
    require_nonnegative_finite(cost.move, "move cost");
    require_nonnegative_finite(cost.obstacle_removal, "obstacle removal cost");
    require_nonnegative_finite(cost.exchange, "exchange cost");
    require_nonnegative_finite(cost.sacrifice, "sacrifice cost");
    require_nonnegative_finite(cost.danger, "danger cost");
    require_nonnegative_finite(cost.tempo, "tempo cost");
    require_nonnegative_finite(cost.congestion, "congestion cost");
    require_nonnegative_finite(cost.uncertainty, "uncertainty cost");
    require_nonnegative_finite(cost.benefit, "benefit");
}

/* {"責務": {"require_node": "節点の添字が範囲内であることを確かめる"}, "処理": ["1: 添字が節点数未満か調べる"], "引数": {"graph": "対象のグラフ", "node": "確かめる節点", "name": "エラー文に出す名前"}, "戻り値": "", "副作用": "なし", "エラー": "範囲外ならinvalid_argument"} */
void require_node(const AttackGraph& graph, const NodeId node, const char* name) {
    if (node >= graph.node_count())
        throw std::invalid_argument(std::string(name) + " node is out of range");
}

/* {"責務": {"require_goals": "目標の節点と費用が有効であることを確かめる"}, "処理": ["1: 各目標の節点を範囲で確かめる", "2: 目標費用を非負の有限値として確かめる"], "引数": {"graph": "対象のグラフ", "goals": "目標の列"}, "戻り値": "", "副作用": "なし", "エラー": "範囲外の節点・不正な費用でinvalid_argument"} */
void require_goals(const AttackGraph& graph, std::span<const GoalTarget> goals) {
    for (const GoalTarget& goal : goals) {
        require_node(graph, goal.node, "goal");
        require_nonnegative_finite(goal.goal_cost, "goal cost");
    }
}

/* {"責務": {"require_sources": "供給元の節点が範囲内であることを確かめる"}, "処理": ["1: 各供給元を範囲で確かめる"], "引数": {"graph": "対象のグラフ", "sources": "供給元の列"}, "戻り値": "", "副作用": "なし", "エラー": "範囲外の節点でinvalid_argument"} */
void require_sources(const AttackGraph& graph, std::span<const NodeId> sources) {
    for (const NodeId source : sources)
        require_node(graph, source, "source");
}

/* {"責務": {"Path": "辺の列とその重みの合計からなる一本の路を表す（内部用）"}, "フィールド": {"edges": "辺の添字の列", "cost": "辺の重みの合計"}} */
struct Path {
    std::vector<EdgeId> edges;
    double cost = 0.0;
};

/* {"責務": {"path_nodes": "辺の列から節点の列を復元する"}, "処理": ["1: 先頭辺の始点を置く", "2: 各辺の終点を順に加える"], "引数": {"graph": "対象のグラフ", "path": "辺の列を持つ路"}, "戻り値": {"nodes": "節点の列（辺が無ければ空）"}, "副作用": "なし", "エラー": "なし"} */
std::vector<NodeId> path_nodes(const AttackGraph& graph, const Path& path) {
    std::vector<NodeId> nodes;
    if (path.edges.empty())
        return nodes;
    nodes.push_back(graph.edge(path.edges.front()).from);
    for (const EdgeId edge : path.edges)
        nodes.push_back(graph.edge(edge).to);
    return nodes;
}

/* {"責務": {"shortest_path": "単一の供給元から目標への最短路を求める（Yen の偏差探索用）"}, "処理": ["1: 供給元を1つにして多元 Dijkstra を実行する", "2: 目標から直前の辺をたどって路を戻す"], "引数": {"graph": "対象のグラフ", "source": "供給元", "target": "目標", "mask": "禁止する節点・辺"}, "戻り値": {"path": "最短路。到達不能なら nullopt"}, "副作用": "なし", "エラー": "範囲外・mask の不一致で invalid_argument"} */
std::optional<Path> shortest_path(const AttackGraph& graph, const NodeId source, const NodeId target,
                                  const SearchMask& mask) {
    const std::array<NodeId, 1> sources{source};
    const ShortestPathTree tree = multi_source_dijkstra(graph, sources, mask);
    if (tree.distance[target] == kUnreachable)
        return std::nullopt;
    Path path;
    path.cost = tree.distance[target];
    NodeId node = target;
    while (tree.via_edge[node].has_value()) {
        const EdgeId edge = *tree.via_edge[node];
        path.edges.push_back(edge);
        node = graph.edge(edge).from;
    }
    std::reverse(path.edges.begin(), path.edges.end());
    return path;
}

/* {"責務": {"to_route": "補助節点つきの路を、元のグラフの攻撃路へ戻す"}, "処理": ["1: 先頭（供給元への辺）と末尾（目標からの辺）を外す", "2: 目標の添字を末尾辺から求める", "3: 内訳を辺ごとに合計する"], "引数": {"graph": "元のグラフ", "augmented": "補助節点つきのグラフ", "path": "補助節点つきの路", "goals": "目標の列", "goal_edge_base": "目標への辺の最初の添字"}, "戻り値": {"route": "攻撃路"}, "副作用": "なし", "エラー": "なし"} */
AttackRoute to_route(const AttackGraph& graph, const AttackGraph& augmented, const Path& path,
                     std::span<const GoalTarget> goals, const EdgeId goal_edge_base) {
    AttackRoute route;
    const EdgeId goal_edge = path.edges.back();
    route.goal_index = goal_edge - goal_edge_base;
    const GoalTarget& goal = goals[route.goal_index];
    route.goal_kind = goal.kind;
    route.goal = goal.node;
    route.goal_cost = goal.goal_cost;
    route.total_cost = path.cost;
    route.source = augmented.edge(path.edges.front()).to;
    route.nodes.push_back(route.source);
    // 先頭と末尾を除いた辺が、元のグラフの辺になる。
    for (std::size_t i = 1; i + 1 < path.edges.size(); ++i) {
        const Edge& edge = graph.edge(path.edges[i]);
        route.edges.push_back(path.edges[i]);
        route.nodes.push_back(edge.to);
        const EdgeCost& cost = edge.cost;
        route.breakdown.move += cost.move;
        route.breakdown.obstacle_removal += cost.obstacle_removal;
        route.breakdown.exchange += cost.exchange;
        route.breakdown.sacrifice += cost.sacrifice;
        route.breakdown.danger += cost.danger;
        route.breakdown.tempo += cost.tempo;
        route.breakdown.congestion += cost.congestion;
        route.breakdown.uncertainty += cost.uncertainty;
        route.breakdown.benefit += cost.benefit;
    }
    return route;
}

/* {"責務": {"same_edges": "2つの路が同じ辺の列かを調べる"}, "処理": ["1: 長さと各辺を比べる"], "引数": {"lhs": "路", "rhs": "路"}, "戻り値": {"same": "同じならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_edges(const Path& lhs, const Path& rhs) {
    return lhs.edges == rhs.edges;
}

/* {"責務": {"direction": "升の一方向の動き（筋・段の増分と、滑るかどうか）を表す（内部用）"}, "フィールド": {"df": "筋の増分", "dr": "段の増分（先手視点で前は負）", "slide": "次の駒まで続けて進めるか"}} */
struct Direction {
    int df = 0;
    int dr = 0;
    bool slide = false;
};

/* {"責務": {"directions_of": "攻撃駒の動きの方向の一覧を返す（先手視点・内部用）"}, "処理": ["1: 駒種に応じて滑る方向・跳ぶ方向・1歩の方向を並べる"], "引数": {"piece": "攻撃駒"}, "戻り値": {"directions": "動きの方向の列"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Direction> directions_of(const AttackPiece piece) {
    switch (piece) {
    case AttackPiece::Rook:
        return {{1, 0, true}, {-1, 0, true}, {0, 1, true}, {0, -1, true}};
    case AttackPiece::Bishop:
        return {{1, 1, true}, {-1, 1, true}, {1, -1, true}, {-1, -1, true}};
    case AttackPiece::Lance:
        return {{0, -1, true}};
    case AttackPiece::Knight:
        return {{-1, -2, false}, {1, -2, false}};
    case AttackPiece::Pawn:
        return {{0, -1, false}};
    // 銀: 前・斜め前2つ・斜め後ろ2つ（先手視点）。
    case AttackPiece::Silver:
        return {{0, -1, false}, {-1, -1, false}, {1, -1, false}, {-1, 1, false}, {1, 1, false}};
    // 金: 前・斜め前2つ・左右・後ろ（先手視点）。成駒の と・成香・成桂・成銀もこの動き。
    case AttackPiece::Gold:
        return {{0, -1, false}, {-1, -1, false}, {1, -1, false}, {-1, 0, false}, {1, 0, false}, {0, 1, false}};
    // 玉: 周囲8方向へ1歩。
    case AttackPiece::King:
        return {{0, -1, false}, {-1, -1, false}, {1, -1, false}, {-1, 0, false},
                {1, 0, false},  {-1, 1, false},  {0, 1, false},  {1, 1, false}};
    // 馬: 角の斜めの滑りに加え、縦横1歩。
    case AttackPiece::Horse:
        return {{1, 1, true},   {-1, 1, true}, {1, -1, true},  {-1, -1, true},
                {0, -1, false}, {0, 1, false}, {-1, 0, false}, {1, 0, false}};
    // 竜: 飛の縦横の滑りに加え、斜め1歩。
    case AttackPiece::Dragon:
        return {{1, 0, true},  {-1, 0, true},  {0, 1, true},   {0, -1, true},
                {1, 1, false}, {-1, 1, false}, {1, -1, false}, {-1, -1, false}};
    }
    throw std::invalid_argument("unknown attack piece");
}

/* {"責務": {"require_board": "盤面の各升の費用が有効であることを確かめる"}, "処理": ["1: 各升の危険費用と除去費用を非負の有限値として確かめる"], "引数": {"board": "盤面"}, "戻り値": "", "副作用": "なし", "エラー": "負または非有限でinvalid_argument"} */
void require_board(const CorridorBoard& board) {
    for (const CorridorCell& cell : board) {
        require_nonnegative_finite(cell.danger_cost, "danger cost");
        require_nonnegative_finite(cell.obstacle_removal, "obstacle removal cost");
        require_nonnegative_finite(cell.relocation_cost.value_or(0.0), "relocation cost");
        require_nonnegative_finite(cell.exchange_cost, "exchange cost");
        require_nonnegative_finite(cell.sacrifice_cost, "sacrifice cost");
        require_nonnegative_finite(cell.tempo_cost, "tempo cost");
        require_nonnegative_finite(cell.uncertainty_cost, "uncertainty cost");
        require_nonnegative_finite(cell.benefit, "benefit");
    }
}

} // namespace

double construction_total(const EdgeCost& cost) noexcept {
    return cost.move + cost.obstacle_removal + cost.exchange + cost.sacrifice + cost.danger + cost.tempo +
           cost.congestion + cost.uncertainty;
}

double edge_weight(const EdgeCost& cost) noexcept {
    // benefit は費用からの減額。下限は0として負辺を作らない。
    return std::max(0.0, construction_total(cost) - cost.benefit);
}

AttackGraph::AttackGraph(const std::size_t node_count) : out_(node_count) {}

NodeId AttackGraph::add_node() {
    out_.emplace_back();
    return out_.size() - 1;
}

EdgeId AttackGraph::add_edge(const NodeId from, const NodeId to, const EdgeCost& cost) {
    require_node(*this, from, "edge from");
    require_node(*this, to, "edge to");
    validate_cost(cost);
    const EdgeId id = edges_.size();
    edges_.push_back(Edge{from, to, cost, edge_weight(cost)});
    out_[from].push_back(id);
    return id;
}

std::size_t AttackGraph::node_count() const noexcept {
    return out_.size();
}

std::size_t AttackGraph::edge_count() const noexcept {
    return edges_.size();
}

const Edge& AttackGraph::edge(const EdgeId id) const {
    return edges_.at(id);
}

std::span<const EdgeId> AttackGraph::out_edges(const NodeId node) const {
    return out_.at(node);
}

ShortestPathTree multi_source_dijkstra(const AttackGraph& graph, std::span<const NodeId> sources,
                                       const SearchMask& mask) {
    if (!mask.banned_nodes.empty() && mask.banned_nodes.size() != graph.node_count())
        throw std::invalid_argument("banned_nodes size must match node count");
    if (!mask.banned_edges.empty() && mask.banned_edges.size() != graph.edge_count())
        throw std::invalid_argument("banned_edges size must match edge count");
    require_sources(graph, sources);

    const std::size_t n = graph.node_count();
    ShortestPathTree tree;
    tree.distance.assign(n, kUnreachable);
    tree.via_edge.assign(n, std::nullopt);

    auto banned_node = [&mask](const NodeId node) { return !mask.banned_nodes.empty() && mask.banned_nodes[node]; };
    auto banned_edge = [&mask](const EdgeId edge) { return !mask.banned_edges.empty() && mask.banned_edges[edge]; };

    using Entry = std::pair<double, NodeId>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
    for (const NodeId source : sources) {
        if (banned_node(source) || tree.distance[source] == 0.0)
            continue;
        tree.distance[source] = 0.0;
        queue.emplace(0.0, source);
    }

    while (!queue.empty()) {
        const auto [dist, node] = queue.top();
        queue.pop();
        if (dist > tree.distance[node])
            continue;
        for (const EdgeId edge_id : graph.out_edges(node)) {
            if (banned_edge(edge_id))
                continue;
            const Edge& edge = graph.edge(edge_id);
            if (banned_node(edge.to))
                continue;
            const double candidate = dist + edge.weight;
            // 厳密に短い時だけ更新するので、同点は先に見つけた路を残す。
            if (candidate < tree.distance[edge.to]) {
                tree.distance[edge.to] = candidate;
                tree.via_edge[edge.to] = edge_id;
                queue.emplace(candidate, edge.to);
            }
        }
    }
    return tree;
}

std::vector<AttackRoute> k_shortest_routes(const AttackGraph& graph, std::span<const NodeId> sources,
                                           std::span<const GoalTarget> goals, const std::size_t k) {
    if (k == 0)
        throw std::invalid_argument("k must be at least 1");
    require_sources(graph, sources);
    require_goals(graph, goals);
    if (sources.empty() || goals.empty())
        return {};

    // 供給元の補助節点 S から各供給元へ、各目標から目標の補助節点 T へ、費用0（目標は目標費用）の辺を張る。
    AttackGraph augmented = graph;
    const NodeId super_source = augmented.add_node();
    const NodeId super_sink = augmented.add_node();
    // 供給元の重複を除く（同じ供給元の辺が2本あると、同じ節点列の路が別の辺列として重複するため）。
    std::vector<NodeId> unique_sources;
    for (const NodeId source : sources) {
        if (std::find(unique_sources.begin(), unique_sources.end(), source) == unique_sources.end())
            unique_sources.push_back(source);
    }
    for (const NodeId source : unique_sources)
        augmented.add_edge(super_source, source, EdgeCost{});
    const EdgeId goal_edge_base = augmented.edge_count();
    for (const GoalTarget& goal : goals) {
        EdgeCost cost;
        cost.move = goal.goal_cost;
        augmented.add_edge(goal.node, super_sink, cost);
    }

    const auto first = shortest_path(augmented, super_source, super_sink, SearchMask{});
    if (!first.has_value())
        return {};

    std::vector<Path> accepted{*first};
    std::vector<Path> candidates;
    while (accepted.size() < k) {
        // 直前に採用した路の各枝から偏差路を探す（Yen の方法）。
        const Path previous = accepted.back();
        const std::vector<NodeId> previous_nodes = path_nodes(augmented, previous);
        for (std::size_t i = 0; i < previous.edges.size(); ++i) {
            const NodeId spur = previous_nodes[i];
            SearchMask mask;
            mask.banned_nodes.assign(augmented.node_count(), false);
            mask.banned_edges.assign(augmented.edge_count(), false);
            // 根の節点（偏差点より前）は通らない。
            for (std::size_t j = 0; j < i; ++j)
                mask.banned_nodes[previous_nodes[j]] = true;
            // 同じ根を持つ採用済みの路が、同じ枝を再び使わないようにする。
            for (const Path& path : accepted) {
                if (path.edges.size() > i &&
                    std::equal(path.edges.begin(), path.edges.begin() + static_cast<std::ptrdiff_t>(i),
                               previous.edges.begin()))
                    mask.banned_edges[path.edges[i]] = true;
            }
            const auto tail = shortest_path(augmented, spur, super_sink, mask);
            if (!tail.has_value())
                continue;
            Path candidate;
            candidate.edges.assign(previous.edges.begin(), previous.edges.begin() + static_cast<std::ptrdiff_t>(i));
            for (std::size_t j = 0; j < i; ++j)
                candidate.cost += augmented.edge(previous.edges[j]).weight;
            candidate.edges.insert(candidate.edges.end(), tail->edges.begin(), tail->edges.end());
            candidate.cost += tail->cost;
            const bool duplicate =
                std::any_of(candidates.begin(), candidates.end(),
                            [&](const Path& p) { return same_edges(p, candidate); }) ||
                std::any_of(accepted.begin(), accepted.end(), [&](const Path& p) { return same_edges(p, candidate); });
            if (!duplicate)
                candidates.push_back(std::move(candidate));
        }
        if (candidates.empty())
            break;
        // 最小費用の候補を採用する。同点は先に作られた候補を選ぶ。
        auto best = candidates.begin();
        for (auto it = candidates.begin(); it != candidates.end(); ++it) {
            if (it->cost < best->cost)
                best = it;
        }
        accepted.push_back(std::move(*best));
        candidates.erase(best);
    }

    std::vector<AttackRoute> routes;
    routes.reserve(accepted.size());
    for (const Path& path : accepted)
        routes.push_back(to_route(graph, augmented, path, goals, goal_edge_base));
    return routes;
}

std::optional<AttackRoute> plan_route(const AttackGraph& graph, std::span<const NodeId> sources,
                                      std::span<const GoalTarget> goals) {
    auto routes = k_shortest_routes(graph, sources, goals, 1);
    if (routes.empty())
        return std::nullopt;
    return std::move(routes.front());
}

std::optional<Bottleneck> find_bottleneck(const AttackGraph& graph, const AttackRoute& route) {
    std::optional<Bottleneck> found;
    for (std::size_t i = 0; i < route.edges.size(); ++i) {
        const EdgeId edge_id = route.edges[i];
        if (edge_id >= graph.edge_count())
            throw std::invalid_argument("route edge is out of range");
        const double local = graph.edge(edge_id).weight;
        // 厳密に大きい時だけ更新するので、同点は経路の手前を選ぶ。
        if (!found.has_value() || local > found->local_cost)
            found = Bottleneck{i, edge_id, local};
    }
    return found;
}

std::optional<AttackRoute> refresh_route(const AttackGraph& graph, const AttackRoute& route,
                                         std::span<const GoalTarget> goals) {
    require_goals(graph, goals);
    if (route.goal_index >= goals.size())
        return std::nullopt;
    const GoalTarget& goal = goals[route.goal_index];
    if (goal.node != route.goal)
        return std::nullopt;
    if (route.nodes.empty())
        throw std::invalid_argument("route has no nodes");
    for (const NodeId node : route.nodes)
        require_node(graph, node, "route");

    AttackRoute updated = route;
    updated.goal_cost = goal.goal_cost;
    updated.goal_kind = goal.kind;
    updated.edges.clear();
    updated.breakdown = RouteBreakdown{};
    double total = goal.goal_cost;
    for (std::size_t i = 0; i + 1 < route.nodes.size(); ++i) {
        // 同じ2節点の間に複数の辺があるときは、最も安い辺を使う（同点は先）。
        std::optional<EdgeId> cheapest;
        for (const EdgeId edge_id : graph.out_edges(route.nodes[i])) {
            const Edge& edge = graph.edge(edge_id);
            if (edge.to != route.nodes[i + 1])
                continue;
            if (!cheapest.has_value() || edge.weight < graph.edge(*cheapest).weight)
                cheapest = edge_id;
        }
        if (!cheapest.has_value())
            return std::nullopt;
        const Edge& edge = graph.edge(*cheapest);
        updated.edges.push_back(*cheapest);
        total += edge.weight;
        updated.breakdown.move += edge.cost.move;
        updated.breakdown.obstacle_removal += edge.cost.obstacle_removal;
        updated.breakdown.exchange += edge.cost.exchange;
        updated.breakdown.sacrifice += edge.cost.sacrifice;
        updated.breakdown.danger += edge.cost.danger;
        updated.breakdown.tempo += edge.cost.tempo;
        updated.breakdown.congestion += edge.cost.congestion;
        updated.breakdown.uncertainty += edge.cost.uncertainty;
        updated.breakdown.benefit += edge.cost.benefit;
    }
    updated.total_cost = total;
    return updated;
}

ReplanResult replan_route(const AttackGraph& graph, std::span<const NodeId> sources, std::span<const GoalTarget> goals,
                          const std::optional<AttackRoute>& previous, const double route_switch_cost) {
    require_nonnegative_finite(route_switch_cost, "route switch cost");
    const auto best = plan_route(graph, sources, goals);
    if (!best.has_value())
        return ReplanResult{std::nullopt, false};
    if (!previous.has_value())
        return ReplanResult{best, false};

    // 既存の路が供給元に残り、盤面変化後も道があるなら、切替費用を払ってまで変えない。
    std::optional<AttackRoute> kept = refresh_route(graph, *previous, goals);
    if (kept.has_value() && std::find(sources.begin(), sources.end(), kept->source) == sources.end())
        kept.reset();
    if (kept.has_value() && kept->total_cost <= best->total_cost + route_switch_cost)
        return ReplanResult{kept, false};

    const bool switched = best->nodes != previous->nodes;
    return ReplanResult{best, switched};
}

std::vector<RouteGainCandidate> evaluate_route_gains(const double route_cost_before,
                                                     std::span<const double> route_costs_after) {
    require_nonnegative_finite(route_cost_before, "route cost before");
    std::vector<RouteGainCandidate> gains;
    gains.reserve(route_costs_after.size());
    for (std::size_t i = 0; i < route_costs_after.size(); ++i) {
        require_nonnegative_finite(route_costs_after[i], "route cost after");
        gains.push_back(RouteGainCandidate{i, route_costs_after[i], route_cost_before - route_costs_after[i]});
    }
    return gains;
}

std::optional<std::size_t> select_best_route_gain(std::span<const RouteGainCandidate> gains) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < gains.size(); ++i) {
        // 厳密に大きい時だけ更新するので、同点は先の候補を残す。
        if (!best.has_value() || gains[i].route_gain > gains[*best].route_gain)
            best = i;
    }
    if (!best.has_value())
        return std::nullopt;
    return gains[*best].index;
}

double obstacle_removal_cost(const ObstacleOptions& options) {
    require_nonnegative_finite(options.capture_cost, "capture cost");
    require_nonnegative_finite(options.displacement_cost, "displacement cost");
    require_nonnegative_finite(options.bypass_cost, "bypass cost");
    require_nonnegative_finite(options.breakthrough_cost, "breakthrough cost");
    return std::min({options.capture_cost, options.displacement_cost, options.bypass_cost, options.breakthrough_cost});
}

NodeId square_index(const std::size_t file, const std::size_t rank) {
    if (file >= kBoardFiles || rank >= kBoardRanks)
        throw std::out_of_range("square is outside the board");
    return rank * kBoardFiles + file;
}

AttackGraph build_piece_graph(const CorridorBoard& board, const AttackPiece piece, const Side side,
                              const double move_cost) {
    require_nonnegative_finite(move_cost, "move cost");
    require_board(board);
    AttackGraph graph(kSquareCount);
    // 後手は段が大きい方へ進むので符号を反転する。先手は先手視点の方向をそのまま使う。
    const int forward = side == Side::Sente ? 1 : -1;
    const std::vector<Direction> directions = directions_of(piece);

    for (std::size_t from = 0; from < kSquareCount; ++from) {
        const int file = static_cast<int>(from % kBoardFiles);
        const int rank = static_cast<int>(from / kBoardFiles);
        for (const Direction& direction : directions) {
            const int dr = direction.dr * forward;
            for (int step = 1; step <= kMaxSlideSteps; ++step) {
                const int to_file = file + direction.df * step;
                const int to_rank = rank + dr * step;
                if (to_file < 0 || to_file >= static_cast<int>(kBoardFiles) || to_rank < 0 ||
                    to_rank >= static_cast<int>(kBoardRanks))
                    break;
                const NodeId to = square_index(static_cast<std::size_t>(to_file), static_cast<std::size_t>(to_rank));
                const CorridorCell& cell = board[to];
                // 自駒の升は、どかせる時だけ渋滞費用を払って入れる（どかせなければ道が塞がっている）。
                if (cell.occupant == Occupant::Own && !cell.relocation_cost)
                    break;
                EdgeCost cost;
                cost.move = move_cost;
                cost.danger = cell.danger_cost;
                cost.benefit = cell.benefit;
                // 相手駒の升では除去にかかる費用を払い、そこで止まる。
                if (cell.occupant == Occupant::Enemy) {
                    cost.obstacle_removal = cell.obstacle_removal;
                    cost.exchange = cell.exchange_cost;
                    cost.sacrifice = cell.sacrifice_cost;
                    cost.uncertainty = cell.uncertainty_cost;
                }
                if (cell.occupant == Occupant::Own)
                    cost.congestion = *cell.relocation_cost;
                if (cell.occupant != Occupant::Empty)
                    cost.tempo = cell.tempo_cost;
                graph.add_edge(from, to, cost);
                if (cell.occupant != Occupant::Empty || !direction.slide)
                    break;
            }
        }
    }
    return graph;
}

NodeId add_drop_source(AttackGraph& graph, const CorridorBoard& board, const double drop_cost) {
    if (graph.node_count() != kSquareCount)
        throw std::invalid_argument("drop source needs a board graph with 81 nodes");
    require_nonnegative_finite(drop_cost, "drop cost");
    require_board(board);
    const NodeId source = graph.add_node();
    for (std::size_t square = 0; square < kSquareCount; ++square) {
        if (board[square].occupant != Occupant::Empty)
            continue;
        EdgeCost cost;
        cost.move = drop_cost;
        // 入る升の危険費用を加える（build_piece_graph の盤上の辺と揃える）。
        cost.danger = board[square].danger_cost;
        graph.add_edge(source, square, cost);
    }
    return source;
}

void BloodTaxLedger::plan(const double planned_cost) {
    require_nonnegative_finite(planned_cost, "planned cost");
    planned_ += planned_cost;
}

void BloodTaxLedger::pay(const CostKind kind, const double amount) {
    require_nonnegative_finite(amount, "paid amount");
    const auto index = static_cast<std::size_t>(kind);
    if (index >= kCostKindCount)
        throw std::invalid_argument("cost kind is out of range");
    paid_[index] += amount;
}

double BloodTaxLedger::planned_total() const noexcept {
    return planned_;
}

double BloodTaxLedger::paid_total() const noexcept {
    double total = 0.0;
    for (const double amount : paid_)
        total += amount;
    return total;
}

double BloodTaxLedger::paid(const CostKind kind) const noexcept {
    const auto index = static_cast<std::size_t>(kind);
    // 範囲外の種類は支払いが無いものとして扱う（pay が範囲外を拒否するので通常は起きない）。
    return index < kCostKindCount ? paid_[index] : 0.0;
}

double BloodTaxLedger::gap() const noexcept {
    return paid_total() - planned_;
}

} // namespace kadoka::attack_route
