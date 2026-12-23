#include "kadoka/fate/fate_objective.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::fate;

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: falseなら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で等しいかを判定する"
  },
  "処理": [
    "1: 差の絶対値を求める",
    "2: 許容差以下かを返す"
  ],
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容差"
  },
  "戻り値": {
    "bool": "許容差以内ならtrue"
  }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-6) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "event": "テスト用の未来1つを作る（値と信頼度は1、線の番号は指定値）"
  },
  "処理": [
    "1: 識別子・線の番号・経路を入れる",
    "2: 値と信頼度を1にする"
  ],
  "引数": {
    "id": "未来の識別子",
    "line_index": "線の番号",
    "routes": "成立経路の一覧"
  },
  "戻り値": {
    "event": "テスト用の未来"
  }
}
*/
FutureEvent event(const std::string& id, const std::size_t line_index,
                  const std::vector<std::vector<std::string>>& routes) {
    FutureEvent e;
    e.id = id;
    e.line_index = line_index;
    e.value = 1.0;
    e.routes = routes;
    return e;
}

/*
{
  "責務": {
    "prereq": "テスト用の証明済み前提を作る（信頼度1・破壊費用1）"
  },
  "処理": [
    "1: 識別子と種類を入れる",
    "2: 証明済み・信頼度1・破壊費用1にする"
  ],
  "引数": {
    "key": "前提の識別子"
  },
  "戻り値": {
    "prerequisite": "テスト用の前提"
  }
}
*/
PrerequisiteInput prereq(const std::string& key) {
    PrerequisiteInput p;
    p.key = key;
    p.type = FateNodeType::PiecePresence;
    p.evidence = EvidenceLevel::Proven;
    p.confidence = 1.0;
    p.destroy_cost = 1.0;
    return p;
}

/*
{
  "責務": {
    "exact_config": "数値の比較に使う、0除算の影響が小さい設定を作る"
  },
  "処理": [
    "1: 既定の設定を取る",
    "2: destroy_epsilon を 1e-9 にする"
  ],
  "引数": {},
  "戻り値": {
    "config": "テスト用の設定"
  }
}
*/
FateObjectiveConfig exact_config() {
    FateObjectiveConfig config;
    config.destroy_epsilon = 1e-9;
    return config;
}

/*
{
  "責務": {
    "expect_invalid": "関数が invalid_argument を投げることを確認する"
  },
  "処理": [
    "1: 関数を実行する",
    "2: invalid_argument が投げられれば成功、投げられなければ失敗とする"
  ],
  "引数": {
    "fn": "実行する処理",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
template <typename Fn> void expect_invalid(Fn fn, const char* message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {
    "test_shared_dependency": "複数の未来で共有される前提を壊す手の方が、単独の前提を壊す手より大きく評価されることを検査する"
  },
  "処理": [
    "1: 前提 A が3つの未来に共有され、B・C・D は1つずつの未来に載るグラフを作る",
    "2: A を壊す手の FateBreakScore が 12 になることを確認する",
    "3: B を壊す手の FateBreakScore が 6 になることを確認する",
    "4: 共有前提の数が1であることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_shared_dependency() {
    FateBuildInput in;
    in.events = {event("rook", 0, {{"A", "B"}}), event("promotion", 1, {{"A", "C"}}), event("bishop", 2, {{"A", "D"}})};
    in.prerequisites = {prereq("A"), prereq("B"), prereq("C"), prereq("D")};
    const FateGraph graph = build_fate_graph(in, FateBudget{});
    const auto config = exact_config();
    const auto before = criticality_map(graph, {}, config);

    check(near(before.at("A"), 9.0), "共有前提 A の Criticality は 9");
    check(near(before.at("B"), 1.0), "単独前提 B の Criticality は 1");

    const double score_a = fate_break_score(graph, before, RootCandidate{"X", 0.0, {"A"}}, config);
    const double score_b = fate_break_score(graph, before, RootCandidate{"Y", 0.0, {"B"}}, config);
    check(near(score_a, 12.0), "A を壊す手の FateBreakScore は 12");
    check(near(score_b, 6.0), "B を壊す手の FateBreakScore は 6");
    check(graph_stats(graph).shared_nodes == 1, "共有前提は A の1つ");
}

/*
{
  "責務": {
    "test_alternative_route": "代替経路（OR）がある前提を壊しても未来が残り、残った前提の必要性が上がるため、得が小さくなることを検査する"
  },
  "処理": [
    "1: 未来 E1 を {A} または {B}、未来 E2 を {C} とする",
    "2: A を壊す手は、E1 が B で残るため得が 0 になることを確認する",
    "3: C を壊す手は、E2 が消えるため得が 1 になることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_alternative_route() {
    FateBuildInput in;
    in.events = {event("invasion", 0, {{"A"}, {"B"}}), event("promotion", 1, {{"C"}})};
    in.prerequisites = {prereq("A"), prereq("B"), prereq("C")};
    const FateGraph graph = build_fate_graph(in, FateBudget{});
    const auto config = exact_config();
    const auto before = criticality_map(graph, {}, config);

    check(near(before.at("A"), 0.5), "OR の片方の前提 A の Criticality は 0.5");
    const double score_a = fate_break_score(graph, before, RootCandidate{"X", 0.0, {"A"}}, config);
    const double score_c = fate_break_score(graph, before, RootCandidate{"Y", 0.0, {"C"}}, config);
    check(near(score_a, 0.0), "代替経路 B が残る時、A を壊す得は 0");
    check(near(score_c, 1.0), "C を壊すと未来が消えるため得は 1");
}

/*
{
  "責務": {
    "test_hypothesis_discount": "未確定の前提は信頼度を割り引かれ、証明済みより小さい得になることを検査する"
  },
  "処理": [
    "1: 未確定の前提 A を持つ未来を作る",
    "2: 既定の割引で得が 1 になることを確認する",
    "3: 割引なしの設定で得が 2 になることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_hypothesis_discount() {
    FateBuildInput in;
    in.events = {event("mate", 0, {{"A"}})};
    in.events[0].value = 2.0;
    PrerequisiteInput a = prereq("A");
    a.evidence = EvidenceLevel::Hypothesis;
    in.prerequisites = {a};
    const FateGraph graph = build_fate_graph(in, FateBudget{});

    FateObjectiveConfig discounted = exact_config();
    const auto before_d = criticality_map(graph, {}, discounted);
    const double score_d = fate_break_score(graph, before_d, RootCandidate{"X", 0.0, {"A"}}, discounted);
    check(near(score_d, 1.0), "未確定の割引後の得は 1");

    FateObjectiveConfig undiscounted = exact_config();
    undiscounted.hypothesis_discount = 1.0;
    const auto before_u = criticality_map(graph, {}, undiscounted);
    const double score_u = fate_break_score(graph, before_u, RootCandidate{"X", 0.0, {"A"}}, undiscounted);
    check(near(score_u, 2.0), "割引なしの得は 2");
}

/*
{
  "責務": {
    "test_budget_nodes": "前提の数の予算を超えた前提は予算外になり、破壊の対象にならないことを検査する"
  },
  "処理": [
    "1: 前提 A・B・C を1つずつの未来に載せる",
    "2: 予算 N=2 で C が予算外になることを確認する",
    "3: C を壊す手の得が 0 になることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_budget_nodes() {
    FateBuildInput in;
    in.events = {event("e1", 0, {{"A"}}), event("e2", 0, {{"B"}}), event("e3", 0, {{"C"}})};
    in.prerequisites = {prereq("A"), prereq("B"), prereq("C")};
    FateBudget budget;
    budget.max_fate_nodes = 2;
    const FateGraph graph = build_fate_graph(in, budget);
    const FateGraphStats stats = graph_stats(graph);
    check(stats.nodes == 3, "前提の数は 3（予算外を含む）");
    check(stats.budget_excluded_nodes == 1, "予算外の前提は 1");

    const auto config = exact_config();
    const auto before = criticality_map(graph, {}, config);
    check(before.count("C") == 0, "予算外の C は Criticality の対象外");
    const double score_c = fate_break_score(graph, before, RootCandidate{"X", 0.0, {"C"}}, config);
    check(near(score_c, 0.0), "予算外の C を壊す手の得は 0");
}

/*
{
  "責務": {
    "test_budget_lines": "K 本より後の線の未来は使わないことを検査する"
  },
  "処理": [
    "1: 線 0 の未来と線 1 の未来を作る",
    "2: K=1 で線 1 の未来と前提 B が除かれることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_budget_lines() {
    FateBuildInput in;
    in.events = {event("e1", 0, {{"A"}}), event("e2", 1, {{"B"}})};
    in.prerequisites = {prereq("A"), prereq("B")};
    FateBudget budget;
    budget.max_opponent_lines = 1;
    const FateGraph graph = build_fate_graph(in, budget);
    check(graph.events.size() == 1, "K=1 では未来は1つ");
    check(graph.nodes.size() == 1 && graph.nodes[0].key == "A", "K=1 では前提は A だけ");
}

/*
{
  "責務": {
    "test_edges": "AND は辺の割合 1、OR は経路ごとの割合になることを検査する"
  },
  "処理": [
    "1: AND の未来 {A,B} と OR の未来 {{C},{D}} を作る",
    "2: 辺の dependency_strength が AND は 1、OR は 0.5 になることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_edges() {
    FateBuildInput in;
    in.events = {event("and", 0, {{"A", "B"}}), event("or", 1, {{"C"}, {"D"}})};
    in.prerequisites = {prereq("A"), prereq("B"), prereq("C"), prereq("D")};
    const FateGraph graph = build_fate_graph(in, FateBudget{});
    check(graph.edges.size() == 4, "辺は 4 本");
    for (const auto& edge : graph.edges) {
        if (edge.event_id == "and")
            check(near(edge.dependency_strength, 1.0), "AND の辺の割合は 1");
        else
            check(near(edge.dependency_strength, 0.5), "OR の辺の割合は 0.5");
    }
}

/*
{
  "責務": {
    "test_safe_floor": "安全床を使うと、基礎評価が最良から許容差を超えて下がる手は選ばれず、床を外すと選ばれることを検査する"
  },
  "処理": [
    "1: 前提 A（得 1）と B（得 0.5）を作る",
    "2: 床ありでは最良 100 から 10 以内の M3 が選ばれることを確認する",
    "3: 床なしでは得の最大の M2 が選ばれることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_safe_floor() {
    FateBuildInput in;
    in.events = {event("e1", 0, {{"A"}}), event("e2", 1, {{"B"}})};
    in.prerequisites = {prereq("A"), prereq("B")};
    const FateGraph graph = build_fate_graph(in, FateBudget{});
    const std::vector<RootCandidate> candidates = {
        RootCandidate{"M1", 100.0, {}},
        RootCandidate{"M2", 50.0, {"A", "B"}},
        RootCandidate{"M3", 95.0, {"B"}},
    };

    FateObjectiveConfig floor = exact_config();
    floor.floor_margin_cp = 10.0;
    const FateSelection with_floor = select_fate_break(graph, candidates, floor);
    check(with_floor.reason == "selected", "床ありの理由は selected");
    check(with_floor.selected_index.has_value(), "床ありでは手が選ばれる");
    check(with_floor.scores[*with_floor.selected_index].move_id == "M3", "床ありでは M3 が選ばれる");
    check(with_floor.scores.size() == 3, "評価した候補は 3 つ");
    check(with_floor.scores[0].move_id == "M1" && with_floor.scores[1].move_id == "M3",
          "評価の順は base_score の高い順");
    check(!with_floor.scores[2].safe, "M2 は安全床の外");

    FateObjectiveConfig pure = floor;
    pure.use_strength_floor = false;
    const FateSelection without_floor = select_fate_break(graph, candidates, pure);
    check(without_floor.scores[*without_floor.selected_index].move_id == "M2", "床なしでは M2 が選ばれる");
}

/*
{
  "責務": {
    "test_tie_break": "得が同じ時は基礎評価が高い手、基礎評価も同じなら入力の先頭を選ぶことを検査する"
  },
  "処理": [
    "1: 得が同じで基礎評価が同じ2手を作り、先頭が選ばれることを確認する",
    "2: 基礎評価が高い手を後ろに置き、その手が選ばれることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_tie_break() {
    FateBuildInput in;
    in.events = {event("e1", 0, {{"A"}})};
    in.prerequisites = {prereq("A")};
    const FateGraph graph = build_fate_graph(in, FateBudget{});
    FateObjectiveConfig config = exact_config();
    config.use_strength_floor = false;

    const FateSelection same =
        select_fate_break(graph, {RootCandidate{"P", 100.0, {"A"}}, RootCandidate{"Q", 100.0, {"A"}}}, config);
    check(same.scores[*same.selected_index].move_id == "P", "同点は入力の先頭");

    const FateSelection higher_base =
        select_fate_break(graph, {RootCandidate{"P", 100.0, {"A"}}, RootCandidate{"Q", 105.0, {"A"}}}, config);
    check(higher_base.scores[*higher_base.selected_index].move_id == "Q", "得が同じなら基礎評価が高い手");
}

/*
{
  "責務": {
    "test_candidate_budget": "候補手は基礎評価の高い順に N 個だけ評価されることを検査する"
  },
  "処理": [
    "1: 3 手のうち N=2 で、基礎評価が最も低い手の得が大きい場合を作る",
    "2: 評価される候補が 2 つで、その手が選ばれないことを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_candidate_budget() {
    FateBuildInput in;
    in.events = {event("e1", 0, {{"A"}})};
    in.prerequisites = {prereq("A")};
    const FateGraph graph = build_fate_graph(in, FateBudget{});
    FateObjectiveConfig config = exact_config();
    config.use_strength_floor = false;
    config.max_root_candidates = 2;
    const FateSelection sel = select_fate_break(
        graph, {RootCandidate{"M1", 100.0, {}}, RootCandidate{"M2", 90.0, {}}, RootCandidate{"M3", 80.0, {"A"}}},
        config);
    check(sel.scores.size() == 2, "評価する候補は 2 つ");
    check(sel.scores[*sel.selected_index].move_id == "M1", "評価外の M3 は選ばれない");
}

/*
{
  "責務": {
    "test_empty_candidates": "候補が無い時は選ばれず、理由が no_candidates になることを検査する"
  },
  "処理": [
    "1: 候補を空にして選択を呼ぶ",
    "2: 選択が無く、理由が no_candidates であることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_empty_candidates() {
    const FateGraph graph;
    const FateSelection sel = select_fate_break(graph, {}, exact_config());
    check(!sel.selected_index.has_value(), "候補が無ければ選ばれない");
    check(sel.reason == "no_candidates", "理由は no_candidates");
}

/*
{
  "責務": {
    "test_validation": "不正な入力と設定が invalid_argument で拒否されることを検査する"
  },
  "処理": [
    "1: 前提キーの重複、未知の前提キー、空の経路、値の範囲外を拒否することを確認する",
    "2: 設定の範囲外と基礎評価の非有限値を拒否することを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_validation() {
    expect_invalid(
        [] {
            FateBuildInput in;
            in.prerequisites = {prereq("A"), prereq("A")};
            build_fate_graph(in, FateBudget{});
        },
        "前提キーの重複を拒否すること");

    expect_invalid(
        [] {
            FateBuildInput in;
            in.events = {event("e", 0, {{"Z"}})};
            in.prerequisites = {prereq("A")};
            build_fate_graph(in, FateBudget{});
        },
        "未知の前提キーを拒否すること");

    expect_invalid(
        [] {
            FateBuildInput in;
            in.events = {event("e", 0, {{}})};
            in.prerequisites = {prereq("A")};
            build_fate_graph(in, FateBudget{});
        },
        "空の経路を拒否すること");

    expect_invalid(
        [] {
            FateBuildInput in;
            in.events = {event("e", 0, {{"A", "A"}})};
            in.prerequisites = {prereq("A")};
            build_fate_graph(in, FateBudget{});
        },
        "経路内の重複キーを拒否すること");

    expect_invalid(
        [] {
            FateBuildInput in;
            in.events = {event("e", 0, {{"A"}})};
            in.events[0].value = std::nan("");
            in.prerequisites = {prereq("A")};
            build_fate_graph(in, FateBudget{});
        },
        "非有限の未来の値を拒否すること");

    expect_invalid(
        [] {
            FateBuildInput in;
            in.events = {event("e", 0, {{"A"}})};
            PrerequisiteInput p = prereq("A");
            p.destroy_cost = -1.0;
            in.prerequisites = {p};
            build_fate_graph(in, FateBudget{});
        },
        "負の破壊費用を拒否すること");

    FateBuildInput in;
    in.events = {event("e", 0, {{"A"}})};
    in.prerequisites = {prereq("A")};
    const FateGraph graph = build_fate_graph(in, FateBudget{});

    expect_invalid(
        [&graph] {
            FateObjectiveConfig config;
            config.hypothesis_discount = 2.0;
            select_fate_break(graph, {RootCandidate{"M", 0.0, {}}}, config);
        },
        "範囲外の割引を拒否すること");

    expect_invalid([&graph] { select_fate_break(graph, {RootCandidate{"M", std::nan(""), {}}}, exact_config()); },
                   "非有限の基礎評価を拒否すること");
}

} // namespace

int main() {
    try {
        test_shared_dependency();
        test_alternative_route();
        test_hypothesis_discount();
        test_budget_nodes();
        test_budget_lines();
        test_edges();
        test_safe_floor();
        test_tie_break();
        test_candidate_budget();
        test_empty_candidates();
        test_validation();
    } catch (const std::exception& e) {
        std::cerr << "fate_test 失敗: " << e.what() << '\n';
        return 1;
    }
    std::cout << "fate_test 成功\n";
    return 0;
}
