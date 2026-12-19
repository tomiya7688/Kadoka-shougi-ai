#include "kadoka/attack_route/attack_route.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::attack_route;

/* {"責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"}, "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": "", "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": {"near": "2つの浮動小数が許容誤差内で等しいかを判定する"}, "処理": ["1: 差の絶対値を許容誤差と比べる"], "引数": {"lhs": "比較値", "rhs": "比較値"}, "戻り値": {"same": "許容誤差内ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/* {"責務": {"expect_throw": "関数が invalid_argument か out_of_range を送出することを確かめる"}, "処理": ["1: 関数を実行する", "2: 例外が出なければ失敗とする"], "引数": {"action": "実行する処理", "message": "失敗理由"}, "戻り値": "", "副作用": "なし", "エラー": "例外が出なければruntime_error"} */
template <typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::out_of_range&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {"責務": {"EdgeWith": "費用の合計だけを指定する辺の作り方を提供する（テスト用）"}, "処理": ["1: move に費用を入れた内訳を返す"], "引数": {"cost": "辺の費用"}, "戻り値": {"cost": "工事費の内訳"}, "副作用": "なし", "エラー": "なし"} */
EdgeCost move_only(const double cost) {
    EdgeCost result;
    result.move = cost;
    return result;
}

/* {"責務": {"test_graph_contract": "節点・辺の検査と非負の重みを確かめる"}, "処理": ["1: 範囲外の節点を拒否する", "2: 負・NaNの費用を拒否する", "3: benefit による減額が0で止まることを確かめる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_graph_contract() {
    AttackGraph graph(2);
    expect_throw([&] { graph.add_edge(0, 5, move_only(1.0)); }, "out-of-range node must be rejected");
    expect_throw([&] { graph.add_edge(0, 1, move_only(-1.0)); }, "negative cost must be rejected");
    expect_throw([&] { graph.add_edge(0, 1, move_only(std::numeric_limits<double>::quiet_NaN())); },
                 "NaN cost must be rejected");
    EdgeCost floored = move_only(1.0);
    floored.benefit = 5.0;
    const EdgeId id = graph.add_edge(0, 1, floored);
    require(near(graph.edge(id).weight, 0.0), "benefit larger than the cost must floor the weight at zero");
    require(graph.add_node() == 2 && graph.node_count() == 3, "add_node must append a node");
}

/* {"責務": {"test_dijkstra_shortest": "単一供給元の最短距離と経路を確かめる"}, "処理": ["1: 直行より迂回が安い有向グラフを作る", "2: 距離と直前の辺をたどる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_dijkstra_shortest() {
    AttackGraph graph(4);
    graph.add_edge(0, 1, move_only(1.0));
    graph.add_edge(1, 2, move_only(1.0));
    graph.add_edge(0, 2, move_only(3.0));
    graph.add_edge(2, 3, move_only(1.0));
    const std::vector<NodeId> sources{0};
    const ShortestPathTree tree = multi_source_dijkstra(graph, sources);
    require(near(tree.distance[3], 3.0), "shortest distance to node 3 must be 3 via the detour");
    require(near(tree.distance[2], 2.0), "shortest distance to node 2 must be 2 via node 1");
    require(tree.via_edge[2].has_value() && graph.edge(*tree.via_edge[2]).from == 1,
            "node 2 must be reached from node 1");
    require(!tree.via_edge[0].has_value(), "a source must have no incoming edge in the tree");
}

/* {"責務": {"test_multi_source_and_mask": "複数供給元の最近の供給元と、禁止節点の扱いを確かめる"}, "処理": ["1: 2つの供給元から距離を求める", "2: 禁止節点を指定して迂回させる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_multi_source_and_mask() {
    AttackGraph graph(5);
    graph.add_edge(0, 1, move_only(1.0));
    graph.add_edge(1, 2, move_only(1.0));
    graph.add_edge(0, 2, move_only(3.0));
    graph.add_edge(4, 3, move_only(1.0));
    graph.add_edge(3, 2, move_only(5.0));
    const std::vector<NodeId> sources{0, 4};
    const ShortestPathTree tree = multi_source_dijkstra(graph, sources);
    require(near(tree.distance[3], 1.0), "node 3 must be reached from the nearer source 4");
    require(near(tree.distance[2], 2.0), "node 2 must use the cheapest of the sources");

    SearchMask mask;
    mask.banned_nodes = {false, true, false, false, false};
    const ShortestPathTree masked = multi_source_dijkstra(graph, sources, mask);
    require(near(masked.distance[2], 3.0), "banning node 1 must force the direct edge 0 -> 2");
    require(masked.distance[1] == std::numeric_limits<double>::infinity(), "a banned node must stay unreachable");

    SearchMask bad;
    bad.banned_nodes = {true};
    expect_throw([&] { static_cast<void>(multi_source_dijkstra(graph, sources, bad)); },
                 "wrong mask size must be rejected");
}

/* {"責務": {"test_goal_set_choice": "GoalSet の目標費用を含めて最小の目標を選ぶことを確かめる"}, "処理": ["1: 玉の目標と王手の目標を持つグラフを作る", "2: 目標費用を含めた最小の目標を確かめる", "3: 目標が無いと nullopt"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_goal_set_choice() {
    AttackGraph graph(4);
    graph.add_edge(0, 1, move_only(1.0));
    graph.add_edge(1, 2, move_only(1.0));
    graph.add_edge(0, 3, move_only(2.0));
    const std::vector<NodeId> sources{0};
    const std::vector<GoalTarget> goals{
        GoalTarget{2, GoalKind::King, 5.0},
        GoalTarget{3, GoalKind::Check, 0.0},
    };
    const auto route = plan_route(graph, sources, goals);
    require(route.has_value(), "a reachable goal set must yield a route");
    require(route->goal_kind == GoalKind::Check && route->goal_index == 1,
            "check goal with total 2 must beat the king goal with total 7");
    require(near(route->total_cost, 2.0), "total cost must include the goal cost");

    const std::vector<NodeId> none;
    require(!plan_route(graph, none, goals).has_value(), "no sources must give no route");
    const std::vector<GoalTarget> unreachable{GoalTarget{1, GoalKind::King, 0.0}};
    AttackGraph isolated(3);
    require(!plan_route(isolated, sources, unreachable).has_value(), "an unreachable goal must give no route");
}

/* {"責務": {"test_k_shortest_diamond": "相異な3本の攻撃路が費用の小さい順に出ることを確かめる"}, "処理": ["1: 3本の路を持つ有向グラフを作る", "2: k=3 と k=5 で本数と順序を確かめる", "3: k=0 を拒否する"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_k_shortest_diamond() {
    AttackGraph graph(5);
    graph.add_edge(0, 1, move_only(1.0));
    graph.add_edge(1, 4, move_only(1.0));
    graph.add_edge(0, 2, move_only(1.0));
    graph.add_edge(2, 4, move_only(2.0));
    graph.add_edge(0, 3, move_only(2.0));
    graph.add_edge(3, 4, move_only(2.0));
    const std::vector<NodeId> sources{0};
    const std::vector<GoalTarget> goals{GoalTarget{4, GoalKind::King, 0.0}};

    const auto three = k_shortest_routes(graph, sources, goals, 3);
    require(three.size() == 3, "three distinct routes must be found");
    require(near(three[0].total_cost, 2.0) && near(three[1].total_cost, 3.0) && near(three[2].total_cost, 4.0),
            "routes must be sorted by total cost");
    require((three[0].nodes == std::vector<NodeId>{0, 1, 4}) && (three[1].nodes == std::vector<NodeId>{0, 2, 4}) &&
                (three[2].nodes == std::vector<NodeId>{0, 3, 4}),
            "the three diamond routes must be distinct");

    const auto five = k_shortest_routes(graph, sources, goals, 5);
    require(five.size() == 3, "only three routes exist, so five must return three");
    expect_throw([&] { static_cast<void>(k_shortest_routes(graph, sources, goals, 0)); }, "k = 0 must be rejected");
}

/* {"責務": {"test_bottleneck": "最も高い局所工事費の辺を選び、同点は手前を選ぶことを確かめる"}, "処理": ["1: 費用の異なる3本の辺の路を作る", "2: 最大の辺を確かめる", "3: 同点の路で手前を選ぶ"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_bottleneck() {
    AttackGraph graph(4);
    graph.add_edge(0, 1, move_only(1.0));
    graph.add_edge(1, 2, move_only(5.0));
    graph.add_edge(2, 3, move_only(2.0));
    const std::vector<NodeId> sources{0};
    const std::vector<GoalTarget> goals{GoalTarget{3, GoalKind::King, 0.0}};
    const auto route = plan_route(graph, sources, goals);
    require(route.has_value(), "chain must yield a route");
    const auto neck = find_bottleneck(graph, *route);
    require(neck.has_value() && neck->position == 1 && near(neck->local_cost, 5.0),
            "bottleneck must be the costly middle edge");

    AttackGraph tie(3);
    tie.add_edge(0, 1, move_only(4.0));
    tie.add_edge(1, 2, move_only(4.0));
    const std::vector<GoalTarget> tie_goal{GoalTarget{2, GoalKind::King, 0.0}};
    const auto tie_route = plan_route(tie, sources, tie_goal);
    const auto tie_neck = find_bottleneck(tie, *tie_route);
    require(tie_neck.has_value() && tie_neck->position == 0, "equal local costs must choose the earlier edge");

    AttackRoute empty;
    empty.source = 0;
    empty.goal = 0;
    require(!find_bottleneck(graph, empty).has_value(), "a route without edges has no bottleneck");
}

/* {"責務": {"build_replan_graph": "再計画の検査用に、直行路と迂回路を持つグラフを作る（テスト用）"}, "処理": ["1: 0→1→2 の直行路と 0→3→2 の迂回路を作る", "2: 直行路の第1辺の費用を指定する"], "引数": {"direct_cost": "直行路の第1辺の費用"}, "戻り値": {"graph": "作ったグラフ"}, "副作用": "なし", "エラー": "なし"} */
AttackGraph build_replan_graph(const double direct_cost) {
    AttackGraph graph(4);
    graph.add_edge(0, 1, move_only(direct_cost));
    graph.add_edge(1, 2, move_only(1.0));
    graph.add_edge(0, 3, move_only(2.0));
    graph.add_edge(3, 2, move_only(2.0));
    return graph;
}

/* {"責務": {"test_dynamic_replanning": "障害で費用が上がったら工事現場を変え、切替費用が大きければ残すことを確かめる"}, "処理": ["1: 直行路で計画する", "2: 障害で費用が上がった後に切替費用0で再計画する", "3: 切替費用が大きい時は既存の路を残す", "4: 道が切れた時は変える"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_dynamic_replanning() {
    const std::vector<NodeId> sources{0};
    const std::vector<GoalTarget> goals{GoalTarget{2, GoalKind::King, 0.0}};
    const AttackGraph before = build_replan_graph(1.0);
    const auto first = plan_route(before, sources, goals);
    require(first.has_value() && first->nodes == (std::vector<NodeId>{0, 1, 2}), "direct route must be planned first");

    const AttackGraph blocked = build_replan_graph(10.0);
    const ReplanResult switched = replan_route(blocked, sources, goals, first, 0.0);
    require(switched.route.has_value() && switched.switched, "a costly obstacle must move the construction site");
    require(switched.route->nodes == (std::vector<NodeId>{0, 3, 2}), "replanning must take the detour");

    const ReplanResult kept = replan_route(blocked, sources, goals, first, 100.0);
    require(kept.route.has_value() && !kept.switched, "a large switch cost must keep the existing route");
    require(near(kept.route->total_cost, 11.0), "a kept route must have its cost refreshed on the changed graph");

    AttackGraph cut(4);
    cut.add_edge(0, 3, move_only(2.0));
    cut.add_edge(3, 2, move_only(2.0));
    const ReplanResult broken = replan_route(cut, sources, goals, first, 100.0);
    require(broken.route.has_value() && broken.switched,
            "a broken route must be replaced even with a large switch cost");

    const ReplanResult fresh = replan_route(before, sources, goals, std::nullopt, 0.0);
    require(fresh.route.has_value() && !fresh.switched, "without a previous route, replanning is not a switch");
    expect_throw([&] { static_cast<void>(replan_route(before, sources, goals, first, -1.0)); },
                 "negative switch cost must be rejected");
}

/* {"責務": {"test_route_gain": "候補手ごとの RouteGain と最良候補の選択を確かめる"}, "処理": ["1: 指す前後の費用から差を求める", "2: 最大の候補を選ぶ", "3: 同点は先の候補・空と負の入力を確かめる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_route_gain() {
    const std::vector<double> after{7.0, 9.0, 10.0};
    const auto gains = evaluate_route_gains(10.0, after);
    require(near(gains[0].route_gain, 3.0) && near(gains[1].route_gain, 1.0) && near(gains[2].route_gain, 0.0),
            "route gain must be cost before minus cost after");
    require(select_best_route_gain(gains) == std::optional<std::size_t>{0}, "the largest gain must be selected");

    const std::vector<double> tied{7.0, 7.0};
    const auto tie_gains = evaluate_route_gains(10.0, tied);
    require(select_best_route_gain(tie_gains) == std::optional<std::size_t>{0},
            "a tie must keep the earlier candidate");

    const std::vector<RouteGainCandidate> none;
    require(!select_best_route_gain(none).has_value(), "no candidates must give no selection");
    const std::vector<double> negative{-1.0};
    expect_throw([&] { static_cast<void>(evaluate_route_gains(10.0, negative)); },
                 "negative route cost must be rejected");
}

/* {"責務": {"test_obstacle_and_square": "障害物の除去費用の最小と、升の添字の範囲を確かめる"}, "処理": ["1: 4つの方法の最小を求める", "2: 負の費用を拒否する", "3: 升の添字と範囲外を確かめる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_obstacle_and_square() {
    ObstacleOptions options;
    options.capture_cost = 3.0;
    options.displacement_cost = 2.0;
    options.bypass_cost = 5.0;
    options.breakthrough_cost = 4.0;
    require(near(obstacle_removal_cost(options), 2.0), "removal cost must be the cheapest option");
    options.displacement_cost = -1.0;
    expect_throw([&] { static_cast<void>(obstacle_removal_cost(options)); }, "negative option must be rejected");

    require(square_index(0, 0) == 0 && square_index(8, 8) == 80 && square_index(3, 2) == 21,
            "square index must be rank * 9 + file");
    expect_throw([&] { static_cast<void>(square_index(9, 0)); }, "file 9 must be outside the board");
}

/* {"責務": {"test_piece_topology": "駒種ごとの動きの辺（飛・桂・香の遮断と、相手駒での停止）を確かめる"}, "処理": ["1: 空盤で飛の辺数を数える", "2: 先手と後手の桂の跳び先を確かめる", "3: 自駒で止まる香と相手駒の除去費用を確かめる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_piece_topology() {
    CorridorBoard empty{};
    const AttackGraph rook = build_piece_graph(empty, AttackPiece::Rook, Side::Sente, 1.0);
    require(rook.out_edges(square_index(4, 4)).size() == 16, "a rook on an empty board must have 16 slide edges");

    const AttackGraph sente_knight = build_piece_graph(empty, AttackPiece::Knight, Side::Sente, 1.0);
    const auto knight_edges = sente_knight.out_edges(square_index(4, 4));
    require(knight_edges.size() == 2, "a sente knight must have two forward jumps");
    require(sente_knight.edge(knight_edges[0]).to == square_index(3, 2) &&
                sente_knight.edge(knight_edges[1]).to == square_index(5, 2),
            "a sente knight must jump toward smaller ranks");

    const AttackGraph gote_knight = build_piece_graph(empty, AttackPiece::Knight, Side::Gote, 1.0);
    require(gote_knight.out_edges(square_index(4, 4)).size() == 2 &&
                gote_knight.edge(gote_knight.out_edges(square_index(4, 4))[0]).to == square_index(3, 6),
            "a gote knight must jump toward larger ranks");

    CorridorBoard lance_board{};
    lance_board[square_index(4, 2)].occupant = Occupant::Own;
    const AttackGraph lance = build_piece_graph(lance_board, AttackPiece::Lance, Side::Sente, 1.0);
    require(lance.out_edges(square_index(4, 8)).size() == 5, "an own piece must stop the lance before it");

    CorridorBoard enemy_board{};
    enemy_board[square_index(4, 5)].occupant = Occupant::Enemy;
    enemy_board[square_index(4, 5)].obstacle_removal = 3.0;
    const AttackGraph blocked = build_piece_graph(enemy_board, AttackPiece::Lance, Side::Sente, 1.0);
    const auto lance_edges = blocked.out_edges(square_index(4, 8));
    require(lance_edges.size() == 3, "a lance must stop on the first enemy piece");
    const Edge& capture = blocked.edge(lance_edges.back());
    require(capture.to == square_index(4, 5) && near(capture.cost.obstacle_removal, 3.0),
            "the capture edge must carry the obstacle removal cost");

    CorridorBoard drop_board{};
    drop_board[square_index(4, 4)].occupant = Occupant::Enemy;
    AttackGraph board_graph = build_piece_graph(drop_board, AttackPiece::Pawn, Side::Sente, 1.0);
    const NodeId drop = add_drop_source(board_graph, drop_board, 2.0);
    require(board_graph.out_edges(drop).size() == kSquareCount - 1, "drops must reach every empty square");
    expect_throw(
        [&] {
            AttackGraph small(3);
            static_cast<void>(add_drop_source(small, drop_board, 1.0));
        },
        "drop source must need an 81-node board graph");
}

/* {"責務": {"test_rook_detour_route": "相手駒を取らずに迂回する最安の飛車の攻撃路を確かめる"}, "処理": ["1: 中段に相手駒がある盤面で飛車の graph を作る", "2: 左端から右端の玉への路を求める", "3: 遮断された中段を通らず、除去費用が0であることを確かめる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_rook_detour_route() {
    CorridorBoard board{};
    board[square_index(4, 4)].occupant = Occupant::Enemy;
    board[square_index(4, 4)].obstacle_removal = 3.0;
    const AttackGraph graph = build_piece_graph(board, AttackPiece::Rook, Side::Sente, 1.0);
    const std::vector<NodeId> sources{square_index(0, 4)};
    const std::vector<GoalTarget> goals{GoalTarget{square_index(8, 4), GoalKind::King, 0.0}};
    const auto route = plan_route(graph, sources, goals);
    require(route.has_value(), "the rook must reach the king by a detour");
    require(near(route->total_cost, 3.0) && near(route->breakdown.obstacle_removal, 0.0),
            "the detour must avoid paying the obstacle removal cost");

    const auto refreshed = refresh_route(graph, *route, goals);
    require(refreshed.has_value() && near(refreshed->total_cost, route->total_cost),
            "refreshing an unchanged route must keep its cost");
}

/* {"責務": {"test_blood_tax_ledger": "計画と支払いの記録、種類別の集計と差を確かめる"}, "処理": ["1: 計画を積む", "2: 種類別の支払いを積む", "3: 合計と差を確かめる", "4: 負の支払いを拒否する"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_blood_tax_ledger() {
    BloodTaxLedger ledger;
    ledger.plan(5.0);
    ledger.plan(2.0);
    require(near(ledger.planned_total(), 7.0), "planned costs must accumulate");
    ledger.pay(CostKind::Sacrifice, 4.0);
    ledger.pay(CostKind::Exchange, 3.0);
    require(near(ledger.paid_total(), 7.0) && near(ledger.gap(), 0.0), "paid total and gap must be correct");
    require(near(ledger.paid(CostKind::Sacrifice), 4.0), "payments must be kept per kind");
    expect_throw([&] { ledger.pay(CostKind::Tempo, -1.0); }, "negative payment must be rejected");
}

/* {"責務": {"test_cost_kind_range": "範囲外の費用の種類を pay が invalid_argument で拒否し、paid が0を返すことを確かめる"}, "処理": ["1: kCostKindCount を種類にした pay が例外を送出することを確かめる", "2: 範囲外の paid が0であることを確かめる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_cost_kind_range() {
    BloodTaxLedger ledger;
    const auto out_of_range = static_cast<CostKind>(kCostKindCount);
    expect_throw([&] { ledger.pay(out_of_range, 1.0); }, "out-of-range cost kind must be rejected by pay");
    require(near(ledger.paid(out_of_range), 0.0), "out-of-range cost kind must read as zero");
    require(near(ledger.paid_total(), 0.0), "a rejected payment must not change the total");
}

/* {"責務": {"test_drop_danger_cost": "相手の利きのある升への打ち込みは、安全な升への打ち込みより費用が高いことを確かめる"}, "処理": ["1: 危険費用の違う2升を持つ盤面で打ち込みの供給元を作る", "2: 供給元から2升への辺の重みを比べる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_drop_danger_cost() {
    CorridorBoard board{};
    const NodeId dangerous = square_index(4, 4);
    const NodeId safe = square_index(0, 0);
    board[dangerous].danger_cost = 5.0;
    AttackGraph graph(kSquareCount);
    const NodeId drop = add_drop_source(graph, board, 1.0);
    auto weight_to = [&](const NodeId to) {
        for (const EdgeId id : graph.out_edges(drop)) {
            if (graph.edge(id).to == to)
                return graph.edge(id).weight;
        }
        throw std::runtime_error("drop edge is missing");
    };
    require(near(weight_to(safe), 1.0), "a drop onto a safe square must cost only the drop cost");
    require(near(weight_to(dangerous), 6.0), "a drop onto a dangerous square must add the danger cost");
    require(weight_to(dangerous) > weight_to(safe), "a drop onto an attacked square must cost more");
}

/* {"責務": {"test_duplicate_sources": "同じ供給元を重複して渡しても、同じ節点列の路が2本返らないことを確かめる"}, "処理": ["1: 節点0から1への1本の辺と、目標の節点1を作る", "2: 供給元を {0, 0} として k=2 で求める", "3: 路が1本だけ返ることを確かめる"], "引数": "なし", "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_duplicate_sources() {
    AttackGraph graph(2);
    graph.add_edge(0, 1, move_only(1.0));
    const std::vector<NodeId> sources{0, 0};
    const std::vector<GoalTarget> goals{GoalTarget{1, GoalKind::King, 0.0}};
    const auto routes = k_shortest_routes(graph, sources, goals, 2);
    require(routes.size() == 1, "duplicate sources must not produce the same node sequence twice");
    require(routes.front().nodes == std::vector<NodeId>({0, 1}), "the single route must go from 0 to 1");
}

} // namespace

int main() {
    /* {"責務": {"main": "全テストを実行し、失敗があれば終了コードを非0にする"}, "戻り値": {"0": "全件成功, 1: 失敗あり"}} */
    const std::vector<std::pair<std::string, void (*)()>> tests{
        {"graph_contract", test_graph_contract},
        {"dijkstra_shortest", test_dijkstra_shortest},
        {"multi_source_and_mask", test_multi_source_and_mask},
        {"goal_set_choice", test_goal_set_choice},
        {"k_shortest_diamond", test_k_shortest_diamond},
        {"bottleneck", test_bottleneck},
        {"dynamic_replanning", test_dynamic_replanning},
        {"route_gain", test_route_gain},
        {"obstacle_and_square", test_obstacle_and_square},
        {"piece_topology", test_piece_topology},
        {"rook_detour_route", test_rook_detour_route},
        {"blood_tax_ledger", test_blood_tax_ledger},
        {"cost_kind_range", test_cost_kind_range},
        {"drop_danger_cost", test_drop_danger_cost},
        {"duplicate_sources", test_duplicate_sources},
    };
    std::size_t passed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            ++passed;
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << "attack_route_test: " << passed << "/" << tests.size() << " passed\n";
    return passed == tests.size() ? 0 : 1;
}
