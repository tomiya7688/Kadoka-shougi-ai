#include "kadoka/graph_search/graph_search.hpp"
#include "kadoka/graph_search/synthetic_dag.hpp"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace gs = kadoka::graph_search;

namespace {

/* {
  "責務": "失敗した契約検証を、位置と理由を添えてテスト失敗にする",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "条件が偽なら std::runtime_error"
} */
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "既定の形の合成ゲームを作る",
  "戻り値": "既定の形（種1、4層、幅4、分岐3）の合成ゲーム",
  "副作用": [],
  "エラー": []
} */
gs::SyntheticLayeredDag default_dag() {
    return gs::SyntheticLayeredDag(gs::SyntheticDagOptions{});
}

/* {
  "責務": "根から到達できる非終局局面の親の数を数える",
  "引数": { "game": "調べる合成ゲーム" },
  "戻り値": "局面の識別子から親の数への対応",
  "処理": ["根から幅優先で辿り、各辺の着手後の局面の親の数を増やす"],
  "副作用": [],
  "エラー": []
} */
std::unordered_map<gs::StateKey, int> count_parents(const gs::Game& game) {
    std::unordered_map<gs::StateKey, int> parents;
    std::vector<gs::StateKey> frontier{game.root()};
    std::unordered_map<gs::StateKey, bool> seen{{game.root(), true}};
    while (!frontier.empty()) {
        const gs::StateKey state = frontier.back();
        frontier.pop_back();
        if (game.is_terminal(state)) {
            continue;
        }
        for (const gs::ChildEdge& edge : game.children(state)) {
            parents[edge.child] += 1;
            if (!seen[edge.child]) {
                seen[edge.child] = true;
                frontier.push_back(edge.child);
            }
        }
    }
    return parents;
}

/* {
  "責務": "合成ゲームの形・値域・決定性と、transposition が起きることを確かめる",
  "処理": [
    "根の合法手数が branching と一致することを確かめる",
    "終局の値と評価値の値域を確かめる",
    "同じ形のゲームが同じ結果を返すことを確かめる",
    "同じ局面へ複数の親から届く局面があることを確かめる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_dag_shape_and_determinism() {
    const gs::SyntheticLayeredDag game = default_dag();
    expect(game.children(game.root()).size() == 3, "根の合法手数が branching と一致しない");
    expect(!game.is_terminal(game.root()), "根が終局になっている");

    const auto parents = count_parents(game);
    int shared = 0;
    for (const auto& entry : parents) {
        shared += entry.second >= 2 ? 1 : 0;
    }
    expect(shared > 0, "既定の形で transposition が起きていない");

    const gs::SyntheticLayeredDag again = default_dag();
    for (const auto& entry : parents) {
        expect(again.evaluate(entry.first) == game.evaluate(entry.first), "評価値が決定的でない");
        expect(game.evaluate(entry.first) >= -1.0 && game.evaluate(entry.first) <= 1.0, "評価値が値域外");
    }
    for (gs::StateKey state = 0; state <= 4 * 4; ++state) {
        if (!game.is_terminal(state)) {
            continue;
        }
        expect(game.children(state).empty(), "終局局面に合法手がある");
        const double value = game.terminal_value(state);
        expect(value >= -1.0 && value <= 1.0, "終局の値が値域外");
    }
}

/* {
  "責務": "不正な形と不正な予算・設定が例外になることを確かめる",
  "処理": [
    "層数が0の形は invalid_argument になる",
    "branching が width を超える形は invalid_argument になる",
    "max_iterations が0の予算は invalid_argument になる",
    "exploration が負の設定は invalid_argument になる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_invalid_inputs_throw() {
    bool threw = false;
    try {
        gs::SyntheticDagOptions options;
        options.layers = 0;
        gs::SyntheticLayeredDag bad(options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "層数0が拒否されない");

    threw = false;
    try {
        gs::SyntheticDagOptions options;
        options.branching = 5;
        options.width = 4;
        gs::SyntheticLayeredDag bad(options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "branching が width を超えても拒否されない");

    const gs::SyntheticLayeredDag game = default_dag();
    threw = false;
    try {
        gs::SearchBudget budget;
        budget.max_iterations = 0;
        gs::run_search(game, gs::SharingMode::kTree, budget, gs::SearchConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "max_iterations=0 が拒否されない");

    threw = false;
    try {
        gs::SearchConfig config;
        config.exploration = -1.0;
        gs::run_search(game, gs::SharingMode::kGraph, gs::SearchBudget{}, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "exploration が負でも拒否されない");
}

/* {
  "責務": "反復・評価・ノードの各上限で止まり、止めた理由を記録することを確かめる",
  "処理": [
    "反復上限だけなら指定回数で止まる",
    "評価回数の上限を超えず、評価上限で止まる",
    "ノード数の上限を超えず、ノード上限で止まる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_budgets_stop_and_report_reason() {
    const gs::SyntheticLayeredDag game = default_dag();

    gs::SearchBudget budget;
    budget.max_iterations = 50;
    const gs::SearchResult by_iterations = gs::run_search(game, gs::SharingMode::kTree, budget, gs::SearchConfig{});
    expect(by_iterations.iterations == 50, "反復上限で止まらない");
    expect(by_iterations.stop_reason == gs::StopReason::kIterations, "反復上限の停止理由が違う");

    budget = gs::SearchBudget{};
    budget.max_iterations = 1000;
    budget.max_evaluations = 10;
    const gs::SearchResult by_evaluations = gs::run_search(game, gs::SharingMode::kTree, budget, gs::SearchConfig{});
    expect(by_evaluations.evaluations == 10, "評価上限を超えたか、届かなかった");
    expect(by_evaluations.stop_reason == gs::StopReason::kEvaluations, "評価上限の停止理由が違う");

    budget = gs::SearchBudget{};
    budget.max_iterations = 1000;
    budget.max_nodes = 5;
    const gs::SearchResult by_nodes = gs::run_search(game, gs::SharingMode::kGraph, budget, gs::SearchConfig{});
    expect(by_nodes.node_count == 5, "ノード上限で止まらない");
    expect(by_nodes.stop_reason == gs::StopReason::kNodes, "ノード上限の停止理由が違う");
}

/* {
  "責務": "木版とgraph版の測定値の関係（共有の効果と重複評価）を確かめる",
  "処理": [
    "graph版は同じ局面を二度評価せず、評価回数は評価した相異なる局面と一致する",
    "graph版のノード数は木版より少ない",
    "木版は同じ局面を別の経路で再評価する",
    "根の合法手の訪問回数の合計は反復回数から1を引いた値になる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_graph_sharing_measurements() {
    const gs::SyntheticLayeredDag game = default_dag();
    gs::SearchBudget budget;
    budget.max_iterations = 300;
    const gs::SearchResult tree = gs::run_search(game, gs::SharingMode::kTree, budget, gs::SearchConfig{});
    const gs::SearchResult graph = gs::run_search(game, gs::SharingMode::kGraph, budget, gs::SearchConfig{});

    expect(graph.duplicate_evaluations == 0, "graph版で同じ局面を重複評価した");
    expect(graph.evaluations == graph.unique_states_evaluated, "graph版の評価回数と相異なる局面数が一致しない");
    expect(tree.evaluations <= tree.iterations, "木版の評価回数が反復回数を超えた");
    expect(tree.duplicate_evaluations > 0, "木版で同じ局面の重複評価が起きていない");
    expect(graph.node_count < tree.node_count, "graph版のノード数が木版より少なくない");

    std::uint64_t root_visits = 0;
    for (const gs::RootMove& move : graph.root_moves) {
        root_visits += move.visits;
    }
    expect(root_visits == graph.iterations - 1, "根の訪問回数の合計が反復回数と合わない");
}

/* {
  "責務": "同じ予算・同じ形なら結果が同一になり、最善手が根の合法手であることを確かめる",
  "処理": [
    "両方式を2回ずつ実行して結果の主要な値を比べる",
    "最善手が根の合法手の一覧に含まれ、着手後の局面が一致することを確かめる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_determinism_and_legal_best_move() {
    const gs::SyntheticLayeredDag game = default_dag();
    gs::SearchBudget budget;
    budget.max_iterations = 200;
    for (const gs::SharingMode mode : {gs::SharingMode::kTree, gs::SharingMode::kGraph}) {
        const gs::SearchResult first = gs::run_search(game, mode, budget, gs::SearchConfig{});
        const gs::SearchResult second = gs::run_search(game, mode, budget, gs::SearchConfig{});
        expect(first.has_move && second.has_move, "根の最善手が得られない");
        expect(first.best_move == second.best_move && first.best_child == second.best_child, "最善手が決定的でない");
        expect(first.node_count == second.node_count && first.evaluations == second.evaluations,
               "測定値が決定的でない");

        bool found = false;
        for (const gs::ChildEdge& edge : game.children(game.root())) {
            if (edge.move == first.best_move) {
                expect(edge.child == first.best_child, "最善手の着手後の局面が合法手と一致しない");
                found = true;
            }
        }
        expect(found, "最善手が根の合法手に無い");
    }
}

/* {
  "責務": "全探索の値が手番側の視点で、根の値が子の値の最大と一致することを確かめる",
  "処理": [
    "根の値が値域内にあることを確かめる",
    "根の値が max(-value(child)) と一致することを確かめる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_exact_solver_negamax_consistency() {
    const gs::SyntheticLayeredDag game = default_dag();
    gs::ExactSolver solver(game);
    const double root_value = solver.value(game.root());
    expect(root_value >= -1.0 && root_value <= 1.0, "根の最適値が値域外");

    double best = -2.0;
    for (const gs::ChildEdge& edge : game.children(game.root())) {
        const double candidate = -solver.value(edge.child);
        best = candidate > best ? candidate : best;
    }
    expect(best == root_value, "根の最適値が子の最大と一致しない");
}

/* {
  "責務": "A/B の判定が悪化を理由として残し、同一の結果では採用することを確かめる",
  "処理": [
    "同一の結果は理由が空で採用になる",
    "graph版の評価回数が多いと NN評価回数の理由が付く",
    "graph版の regret が大きいと探索品質の理由が付く",
    "rejected の結果は evidence の行に rejected と理由を含む"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_judge_keeps_rejected_evidence() {
    gs::SearchResult tree;
    tree.evaluations = 10;
    tree.node_count = 20;
    gs::SearchResult graph = tree;
    expect(gs::judge_ab(tree, graph, 0.5, 0.5).empty(), "同一の結果が悪化扱いになった");

    graph.evaluations = 11;
    const std::vector<std::string> reasons = gs::judge_ab(tree, graph, 0.5, 0.75);
    expect(reasons.size() == 2, "悪化の理由の数が違う");

    gs::AbReport report;
    report.tree = tree;
    report.graph = graph;
    report.tree_regret = 0.5;
    report.graph_regret = 0.75;
    report.reasons = reasons;
    report.rejected = true;
    const std::string line = gs::format_evidence_line("sample", report);
    expect(line.find("verdict=rejected") != std::string::npos, "rejected の記録が無い");
    expect(line.find("NN評価回数") != std::string::npos, "悪化の理由が記録されていない");
    expect(line.find('\n') == std::string::npos, "evidence が1行になっていない");
}

/* {
  "責務": "A/B の実行結果が内部で一貫していることを確かめる",
  "処理": [
    "rejected は reasons が空でないことと一致する",
    "両方式の regret は0以上",
    "記録の行に両方式の項目が含まれる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_run_ab_is_consistent() {
    const gs::SyntheticLayeredDag game = default_dag();
    gs::SearchBudget budget;
    budget.max_iterations = 300;
    const gs::AbReport report = gs::run_ab(game, budget, gs::SearchConfig{});
    expect(report.rejected == !report.reasons.empty(), "rejected と reasons が一致しない");
    expect(report.tree_regret >= 0.0 && report.graph_regret >= 0.0, "regret が負");
    const std::string line = gs::format_evidence_line("sample", report);
    expect(line.find("tree_regret=") != std::string::npos && line.find("graph_regret=") != std::string::npos,
           "evidence の行に方式ごとの項目が無い");
}

/* {
  "責務": "rejected の evidence が追記専用の保存で消えず、改行を含む行は拒否されることを確かめる",
  "処理": [
    "一時ファイルへ2行を追記し、先の行が残ることを確かめる",
    "改行を含む行は std::invalid_argument になることを確かめる",
    "一時ファイルを削除する"
  ],
  "戻り値": "なし",
  "副作用": ["一時ファイルを作成して削除する"],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_evidence_is_appended_not_overwritten() {
    const std::string path = "kadoka_pure_graph_search_evidence_test.txt";
    std::remove(path.c_str());
    gs::append_evidence_line(path, "case=first verdict=rejected");
    gs::append_evidence_line(path, "case=second verdict=accepted");
    std::ifstream in(path);
    expect(static_cast<bool>(in), "evidence のファイルが作られていない");
    std::string first;
    std::string second;
    std::string extra;
    expect(static_cast<bool>(std::getline(in, first)), "1行目が読めない");
    expect(static_cast<bool>(std::getline(in, second)), "2行目が読めない");
    expect(!std::getline(in, extra), "余分な行がある");
    expect(first == "case=first verdict=rejected", "先の rejected 行が消えた");
    expect(second == "case=second verdict=accepted", "後の行が正しく追記されていない");
    in.close();
    std::remove(path.c_str());

    bool rejected_newline = false;
    try {
        gs::append_evidence_line(path, "a\nb");
    } catch (const std::invalid_argument&) {
        rejected_newline = true;
    }
    expect(rejected_newline, "改行を含む行が拒否されない");
    expect(!std::ifstream(path).good(), "拒否した行でファイルが作られた");
}

/* {
  "責務": "予算の使い方の注記が、停止理由と反復回数の違いを正しく拾うことを確かめる",
  "処理": [
    "同じ停止理由と反復回数なら注記は空",
    "停止理由が違えば注記が1件増える",
    "反復回数も違えば注記が2件になる"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "検証に失敗すると std::runtime_error"
} */
void test_budget_use_notes() {
    gs::SearchResult tree;
    tree.stop_reason = gs::StopReason::kEvaluations;
    tree.iterations = 8;
    gs::SearchResult graph = tree;
    expect(gs::budget_use_notes(tree, graph).empty(), "同じ停止条件なのに注記が出た");

    graph.stop_reason = gs::StopReason::kIterations;
    expect(gs::budget_use_notes(tree, graph).size() == 1, "停止理由の違いが注記されない");

    graph.iterations = 9;
    expect(gs::budget_use_notes(tree, graph).size() == 2, "反復回数の違いが注記されない");
}

} // namespace

int main() {
    const struct {
        const char* name;
        void (*run)();
    } tests[] = {
        {"dag_shape_and_determinism", test_dag_shape_and_determinism},
        {"invalid_inputs_throw", test_invalid_inputs_throw},
        {"budgets_stop_and_report_reason", test_budgets_stop_and_report_reason},
        {"graph_sharing_measurements", test_graph_sharing_measurements},
        {"determinism_and_legal_best_move", test_determinism_and_legal_best_move},
        {"exact_solver_negamax_consistency", test_exact_solver_negamax_consistency},
        {"judge_keeps_rejected_evidence", test_judge_keeps_rejected_evidence},
        {"budget_use_notes", test_budget_use_notes},
        {"run_ab_is_consistent", test_run_ab_is_consistent},
        {"evidence_is_appended_not_overwritten", test_evidence_is_appended_not_overwritten},
    };
    for (const auto& test : tests) {
        try {
            test.run();
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << test.name << ": " << error.what() << "\n";
            return 1;
        }
    }
    std::cout << "pure_graph_search_test: OK\n";
    return 0;
}
