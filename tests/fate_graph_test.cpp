#include "kadoka/fate/fate_graph.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::fate;

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "処理": ["1: 条件を確認する", "2: falseなら失敗理由を例外で通知する"],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": []
}
*/
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "check_near": "2つの実数が相対誤差1e-6以内で等しいかを確かめる" },
  "引数": {
    "actual": "実測値",
    "expected": "期待値",
    "message": "失敗理由"
  },
  "戻り値": []
}
*/
void check_near(const double actual, const double expected, const char* message) {
    const double scale = std::max(1.0, std::abs(expected));
    check(std::abs(actual - expected) <= scale * 1e-6, message);
}

/*
{
  "責務": { "expect_invalid": "関数がstd::invalid_argumentを投げることを確かめる" },
  "引数": {
    "action": "検査する処理",
    "message": "失敗理由"
  },
  "戻り値": []
}
*/
void expect_invalid(const std::function<void()>& action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// 前提ノードを作る補助
FateNode node(FateNodeId id, double necessity, double damage, double confidence, double destroy_cost) {
    FateNode value;
    value.id = id;
    value.type = FateNodeType::PiecePresence;
    value.necessity = necessity;
    value.damage = damage;
    value.confidence = confidence;
    value.destroy_cost = destroy_cost;
    return value;
}

// 辺を作る補助
FateEdge edge(FateNodeId from, FateNodeId to, FateEdgeStatus status = FateEdgeStatus::Proven) {
    FateEdge value;
    value.prerequisite = from;
    value.consequence = to;
    value.dependency_strength = 1.0;
    value.status = status;
    return value;
}

// 未来を作る補助
FutureGoal goal(std::uint32_t id, FateNodeId root) {
    FutureGoal value;
    value.goal_id = id;
    value.event_type = FutureEventType::MateAttack;
    value.root = root;
    return value;
}

// 共有依存の検査に使うグラフ。
// 1 と 2 は未来10へ、1 は未来11へ、5 は 1 経由で未来10と11へ、2 経由でも未来10へ届く。
// 3 は未来12へ、4 は未来11へ届く。5→1 の辺だけ未証明。
FateGraph shared_fixture() {
    FateGraph graph;
    for (FateNodeId id = 1; id <= 5; ++id) {
        graph.nodes.push_back(node(id, 1.0, 1.0, 1.0, 1.0));
    }
    for (FateNodeId id = 10; id <= 12; ++id) {
        graph.nodes.push_back(node(id, 1.0, 1.0, 1.0, 1.0));
    }
    graph.edges.push_back(edge(1, 10));
    graph.edges.push_back(edge(2, 10));
    graph.edges.push_back(edge(1, 11));
    graph.edges.push_back(edge(3, 12));
    graph.edges.push_back(edge(4, 11));
    graph.edges.push_back(edge(5, 1, FateEdgeStatus::Unproven));
    graph.edges.push_back(edge(5, 2));
    graph.goals.push_back(goal(1, 10));
    graph.goals.push_back(goal(2, 11));
    graph.goals.push_back(goal(3, 12));
    return graph;
}

// 選択と得点の検査に使う小さいグラフ。
// 1 は未来10と11の両方の前提（共有依存2）、2 は未来10だけの前提（共有依存1）。
FateGraph selection_fixture() {
    FateGraph graph;
    graph.nodes.push_back(node(1, 1.0, 2.0, 1.0, 1.0));
    graph.nodes.push_back(node(2, 0.5, 1.0, 0.5, 2.0));
    graph.nodes.push_back(node(10, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(11, 1.0, 1.0, 1.0, 1.0));
    graph.edges.push_back(edge(1, 10));
    graph.edges.push_back(edge(2, 10));
    graph.edges.push_back(edge(1, 11));
    graph.goals.push_back(goal(1, 10));
    graph.goals.push_back(goal(2, 11));
    return graph;
}

// 候補手1つを作る補助
CandidateMove candidate(std::uint32_t index, double base, std::vector<NodeStateAfterMove> after) {
    CandidateMove value;
    value.move_index = index;
    value.base_score = base;
    value.after = std::move(after);
    return value;
}

// 前提ノードの後の状態を作る補助
NodeStateAfterMove after_state(FateNodeId id, double necessity, double confidence, double destroy_cost) {
    NodeStateAfterMove value;
    value.node = id;
    value.necessity = necessity;
    value.confidence = confidence;
    value.destroy_cost = destroy_cost;
    return value;
}

// 共有依存は同じ未来を1回だけ数え、未来ノード自身は数えない
void test_shared_dependency_counts_distinct_goals() {
    const auto nodes = evaluate_criticality(shared_fixture());
    auto find = [&nodes](FateNodeId id) -> const NodeCriticality& {
        for (const auto& entry : nodes) {
            if (entry.node == id) {
                return entry;
            }
        }
        throw std::runtime_error("node not found");
    };
    check(find(1).shared_dependency == 2, "1 は未来10と11に依存する");
    check(find(2).shared_dependency == 1, "2 は未来10に依存する");
    check(find(3).shared_dependency == 1, "3 は未来12に依存する");
    check(find(4).shared_dependency == 1, "4 は未来11に依存する");
    check(find(5).shared_dependency == 2, "5 は1経由と2経由の両方があっても未来10は1回、未来11も1回");
    check(find(10).shared_dependency == 0, "未来ノード自身は前提として数えない");
    check(find(11).shared_dependency == 0, "未来ノード自身は前提として数えない");
    check(find(1).unproven_incoming_edges == 1, "5→1 の未証明の辺を1つと数える");
    check(find(2).unproven_incoming_edges == 0, "証明済みの辺だけの前提は未証明を数えない");
}

// 臨界度の式の値と、分母が0の時の有限性
void test_criticality_formula() {
    check_near(criticality_value(0.5, 2.0, 3, 0.8, 0.5), 4.8, "臨界度の式の値");
    const double zero_cost = criticality_value(1.0, 1.0, 1, 1.0, 0.0);
    check(std::isfinite(zero_cost) && zero_cost > 1e8, "壊す費用が0でも分母の下限で有限になる");
    check(criticality_value(1.0, 1.0, 0, 1.0, 1.0) == 0.0, "共有依存が0の前提の臨界度は0");
}

// 前提を壊す候補の得点は、臨界度の減少の和になり、増える場合は負になる
void test_fate_break_score() {
    const auto before = evaluate_criticality(selection_fixture());
    // 1 の臨界度は 1*2*2*1/1 = 4。2 の臨界度は 0.5*1*1*0.5/2 = 0.125
    check_near(before[0].criticality, 4.0, "前の臨界度（1）");
    check_near(before[1].criticality, 0.125, "前の臨界度（2）");

    // 1 の必要度を0にすると 4 減る
    check_near(fate_break_score(before, candidate(7, 0.0, {after_state(1, 0.0, 1.0, 1.0)})), 4.0, "前提1を消す得点");
    // 2 の必要度を0にして壊すと 0.125 減る
    check_near(fate_break_score(before, candidate(8, 0.0, {after_state(2, 0.0, 0.5, 2.0)})), 0.125, "前提2を消す得点");
    // 2 の壊す費用が1になると臨界度が 0.25 に増え、得点は負になる
    check_near(fate_break_score(before, candidate(9, 0.0, {after_state(2, 0.5, 0.5, 1.0)})), -0.125,
               "費用が増えた前提の得点は負");
    // 前提1を消し、前提2を消すと、得点は両方の和
    check_near(
        fate_break_score(before, candidate(10, 0.0, {after_state(1, 0.0, 1.0, 1.0), after_state(2, 0.0, 0.5, 2.0)})),
        4.125, "複数の前提の得点は和");
    // 一覧にない前提は変わらない
    check_near(fate_break_score(before, candidate(11, 0.0, {})), 0.0, "変わらない候補の得点は0");
}

// 強さの下限の内側で、前提破壊の得点が最大の手を選ぶ
void test_selection_respects_floor() {
    const auto graph = selection_fixture();
    const std::vector<CandidateMove> candidates = {
        candidate(1, 0.50, {after_state(2, 0.0, 0.5, 2.0)}),                                // 得点 0.125
        candidate(2, 0.47, {after_state(1, 0.0, 1.0, 1.0)}),                                // 得点 4.0、下限内
        candidate(3, 0.30, {after_state(1, 0.0, 1.0, 1.0), after_state(2, 0.0, 0.5, 2.0)}), // 下限外
    };
    const auto selection = select_fate_break_move(graph, candidates, FateSelectionConfig{});
    check(selection.stop_reason == FateStopReason::Selected, "候補があれば選択される");
    check(selection.move_index.has_value() && *selection.move_index == 2, "下限内で得点が最大の手 2 を選ぶ");
    check(selection.evaluated.size() == 3, "3手とも評価対象に入る");
    check(!selection.evaluated[2].within_floor, "基礎評価が下限外の手は選択対象外");
    check(selection.evaluated[2].move_index == 3, "評価順は基礎評価の高い順");

    FateSelectionConfig no_floor;
    no_floor.apply_strength_floor = false;
    const auto unrestricted = select_fate_break_move(graph, candidates, no_floor);
    check(unrestricted.move_index.has_value() && *unrestricted.move_index == 3, "下限を外すと得点 4.125 の手 3 を選ぶ");
}

// 得点が同じ手は基礎評価の高い手を選び、それも同じなら move_index の小さい手を選ぶ
void test_selection_tie_break() {
    const auto graph = selection_fixture();
    const std::vector<CandidateMove> candidates = {
        candidate(9, 0.40, {after_state(1, 0.0, 1.0, 1.0)}),
        candidate(4, 0.40, {after_state(1, 0.0, 1.0, 1.0)}),
    };
    const auto selection = select_fate_break_move(graph, candidates, FateSelectionConfig{});
    check(selection.move_index.has_value() && *selection.move_index == 4, "同点は move_index の小さい手 4 を選ぶ");
}

// 候補が空なら手を選ばず、NoCandidates で止まる
void test_empty_candidates() {
    const auto selection = select_fate_break_move(selection_fixture(), {}, FateSelectionConfig{});
    check(selection.stop_reason == FateStopReason::NoCandidates, "空候補は NoCandidates");
    check(!selection.move_index.has_value(), "空候補では手を選ばない");
    check(selection.evaluated.empty(), "空候補では評価しない");
}

// 基礎評価の上位 top_n 手だけを評価する
void test_top_n_budget() {
    const auto graph = selection_fixture();
    std::vector<CandidateMove> candidates;
    for (std::uint32_t index = 1; index <= 8; ++index) {
        candidates.push_back(candidate(index, 0.50, {}));
    }
    // 基礎評価が最も低い手だけが前提破壊の得点を持つ
    candidates.push_back(candidate(99, 0.10, {after_state(1, 0.0, 1.0, 1.0)}));

    FateSelectionConfig eight;
    eight.apply_strength_floor = false;
    const auto limited = select_fate_break_move(graph, candidates, eight);
    check(limited.evaluated.size() == 8, "top_n 8 では9手目を評価しない");
    check(limited.move_index.has_value() && *limited.move_index == 1,
          "上位8手の中では得点が同じなので move_index 1 を選ぶ");

    FateSelectionConfig nine = eight;
    nine.top_n = 9;
    const auto wide = select_fate_break_move(graph, candidates, nine);
    check(wide.evaluated.size() == 9, "top_n 9 では9手とも評価する");
    check(wide.move_index.has_value() && *wide.move_index == 99, "予算を広げると手 99 を選ぶ");
}

// 不正な入力は std::invalid_argument で拒否する
void test_invalid_inputs_rejected() {
    expect_invalid(
        [] {
            FateGraph graph = selection_fixture();
            graph.nodes[0].necessity = 1.5;
            validate_fate_graph(graph, 32);
        },
        "necessity が1を超える入力を拒否する");

    expect_invalid(
        [] {
            FateGraph graph = selection_fixture();
            graph.edges.push_back(edge(10, 1));
            validate_fate_graph(graph, 32);
        },
        "巡回する辺を拒否する");

    expect_invalid(
        [] {
            FateGraph graph = selection_fixture();
            graph.edges.push_back(edge(99, 10));
            validate_fate_graph(graph, 32);
        },
        "存在しない前提ノードへの辺を拒否する");

    expect_invalid([] { validate_fate_graph(selection_fixture(), 3); }, "前提ノード数が予算を超える入力を拒否する");

    expect_invalid(
        [] {
            FateGraph graph = selection_fixture();
            graph.goals.push_back(goal(7, 99));
            validate_fate_graph(graph, 32);
        },
        "存在しない根ノードの未来を拒否する");

    expect_invalid(
        [] {
            static_cast<void>(select_fate_break_move(
                selection_fixture(), {candidate(1, 0.5, {}), candidate(1, 0.4, {})}, FateSelectionConfig{}));
        },
        "move_index の重複を拒否する");

    expect_invalid(
        [] {
            FateSelectionConfig config;
            config.top_n = 0;
            static_cast<void>(select_fate_break_move(selection_fixture(), {candidate(1, 0.5, {})}, config));
        },
        "top_n 0 を拒否する");

    expect_invalid(
        [] {
            FateSelectionConfig config;
            config.epsilon_cp = -0.01;
            static_cast<void>(select_fate_break_move(selection_fixture(), {candidate(1, 0.5, {})}, config));
        },
        "負の epsilon_cp を拒否する");

    expect_invalid(
        [] {
            static_cast<void>(fate_break_score(evaluate_criticality(selection_fixture()),
                                               candidate(1, 0.5, {after_state(99, 0.0, 1.0, 1.0)})));
        },
        "before に無い前提ノードを拒否する");
}

// 列挙の名前は種類ごとに異なる
void test_names() {
    check(to_string(FutureEventType::MateAttack) == "mate_attack", "未来事象の名前");
    check(to_string(FateNodeType::KingEscapeRemoved) == "king_escape_removed", "前提ノードの名前");
}

// 予算の既定値は提案上限と同じで、範囲外の値を拒否する
void test_fate_budget() {
    validate_fate_budget(FateBudget{});
    check(FateBudget{}.top_n == 8 && FateBudget{}.top_k == 4 && FateBudget{}.max_fate_nodes == 32,
          "予算の既定値は #387 の提案値");

    expect_invalid(
        [] {
            FateBudget budget;
            budget.top_k = 5; // #387 提案上限 K <= 4 を超える
            validate_fate_budget(budget);
        },
        "top_k の上限超過を拒否する");

    expect_invalid(
        [] {
            FateBudget budget;
            budget.max_fate_nodes = 0;
            validate_fate_budget(budget);
        },
        "max_fate_nodes 0 を拒否する");

    expect_invalid(
        [] {
            FateBudget budget;
            budget.top_n = 9; // #387 提案上限 N <= 8 を超える
            validate_fate_budget(budget);
        },
        "top_n の上限超過を拒否する");
}

// テレメトリの要約は数を写し、強さが0の辺を未証明の数に含めない
void test_fate_trace() {
    FateGraph graph = selection_fixture();
    graph.edges.push_back(edge(2, 11, FateEdgeStatus::Unproven));
    graph.edges.push_back(edge(1, 11, FateEdgeStatus::Unproven));
    graph.edges.back().dependency_strength = 0.0; // 依存として数えない

    const std::vector<CandidateMove> candidates = {
        candidate(1, 0.5, {after_state(1, 0.5, 1.0, 1.0)}),
        candidate(2, 0.4, {}),
        candidate(3, 0.0, {}),
    };
    FateSelectionConfig config;
    config.epsilon_cp = 0.05;
    const FateSelection selection = select_fate_break_move(graph, candidates, config);
    const FateTrace trace = summarize_fate_trace(graph, selection);

    check(trace.node_count == 4 && trace.goal_count == 2, "ノードと未来の数");
    check(trace.edge_count == 5, "辺の数は強さ0の辺を含む");
    check(trace.unproven_edge_count == 1, "未証明の依存辺だけを数える");
    check(trace.evaluated_count == 3, "予算内で評価した候補の数");
    check(trace.within_floor_count == 1, "強さの下限を満たした候補の数（最良の手だけ）");
    check(trace.stop_reason == FateStopReason::Selected, "停止理由は Selected");
    check(trace.selected_move_index.has_value() && *trace.selected_move_index == selection.move_index.value(),
          "選ばれた手を写す");

    const FateTrace empty = summarize_fate_trace(FateGraph{}, FateSelection{});
    check(empty.stop_reason == FateStopReason::NoCandidates && !empty.selected_move_index.has_value(),
          "候補がない時は NoCandidates で手を持たない");
}

// 代替の組（Or）の検査。結果 10 へ Or の辺が 1・2 から入り、And の辺が 3 から入る。
// 組が2本あるので 1・2 は共有依存に数えず、3 だけが未来10に数えられる。
void test_or_alternatives_not_counted() {
    FateGraph graph;
    graph.nodes.push_back(node(1, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(2, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(3, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(10, 1.0, 1.0, 1.0, 1.0));
    FateEdge alt1 = edge(1, 10);
    alt1.join = FateJoin::Or;
    FateEdge alt2 = edge(2, 10);
    alt2.join = FateJoin::Or;
    graph.edges.push_back(alt1);
    graph.edges.push_back(alt2);
    graph.edges.push_back(edge(3, 10));
    graph.goals.push_back(goal(1, 10));

    const auto result = evaluate_criticality(graph);
    check(result[0].shared_dependency == 0, "代替の組の前提 1 が共有依存に数えられた");
    check(result[1].shared_dependency == 0, "代替の組の前提 2 が共有依存に数えられた");
    check(result[2].shared_dependency == 1, "全部必要な前提 3 が共有依存に数えられない");
}

// 代替の組が1本だけなら And と同じに数える。
void test_single_or_counts_as_and() {
    FateGraph graph;
    graph.nodes.push_back(node(1, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(10, 1.0, 1.0, 1.0, 1.0));
    FateEdge alone = edge(1, 10);
    alone.join = FateJoin::Or;
    graph.edges.push_back(alone);
    graph.goals.push_back(goal(1, 10));

    const auto result = evaluate_criticality(graph);
    check(result[0].shared_dependency == 1, "代替が1本の前提が And と同じに数えられない");
}

// 代替の組の先の前提は、組を通らないので数えない。
void test_or_branch_upstream_not_counted() {
    FateGraph graph;
    graph.nodes.push_back(node(1, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(2, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(4, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(10, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(11, 1.0, 1.0, 1.0, 1.0));
    FateEdge alt1 = edge(1, 10);
    alt1.join = FateJoin::Or;
    FateEdge alt2 = edge(2, 10);
    alt2.join = FateJoin::Or;
    graph.edges.push_back(alt1);
    graph.edges.push_back(alt2);
    graph.edges.push_back(edge(4, 1));
    graph.goals.push_back(goal(1, 10));

    const auto result = evaluate_criticality(graph);
    check(result[0].shared_dependency == 0, "代替の組の先の前提 4 が数えられた");
}

// join の値が範囲外なら拒否される。
void test_invalid_join_rejected() {
    FateGraph graph;
    graph.nodes.push_back(node(1, 1.0, 1.0, 1.0, 1.0));
    graph.nodes.push_back(node(10, 1.0, 1.0, 1.0, 1.0));
    FateEdge bad = edge(1, 10);
    bad.join = static_cast<FateJoin>(7);
    graph.edges.push_back(bad);
    graph.goals.push_back(goal(1, 10));

    bool thrown = false;
    try {
        (void)evaluate_criticality(graph);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "範囲外の join が拒否されない");
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"shared_dependency_counts_distinct_goals", test_shared_dependency_counts_distinct_goals},
        {"criticality_formula", test_criticality_formula},
        {"fate_break_score", test_fate_break_score},
        {"selection_respects_floor", test_selection_respects_floor},
        {"selection_tie_break", test_selection_tie_break},
        {"empty_candidates", test_empty_candidates},
        {"top_n_budget", test_top_n_budget},
        {"invalid_inputs_rejected", test_invalid_inputs_rejected},
        {"names", test_names},
        {"fate_budget", test_fate_budget},
        {"fate_trace", test_fate_trace},
        {"or_alternatives_not_counted", test_or_alternatives_not_counted},
        {"single_or_counts_as_and", test_single_or_counts_as_and},
        {"or_branch_upstream_not_counted", test_or_branch_upstream_not_counted},
        {"invalid_join_rejected", test_invalid_join_rejected},
    };

    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "ok: " << name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "failed: " << name << ": " << error.what() << '\n';
            return 1;
        }
    }
    return 0;
}
