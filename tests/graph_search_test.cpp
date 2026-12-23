#undef NDEBUG
#include "kadoka/graph_search/graph_search.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::graph_search;

namespace {

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": "同じ手なら true"
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "is_legal_move": "手が局面の合法手の一つかを Core の生成結果で確かめる" },
  "引数": { "position": "局面", "move": "確かめる手" },
  "戻り値": "合法手なら true"
}
*/
bool is_legal_move(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "make_material": "代用評価器を新しく作る（比較ごとに状態を混ぜないため）" },
  "戻り値": "評価器の unique_ptr"
}
*/
std::unique_ptr<PolicyValueEvaluator> make_material() {
    return std::make_unique<MaterialPolicyValueEvaluator>(1000);
}

/*
{
  "責務": { "test_position_key_ignores_ply": "手数だけが違う局面の識別子が一致することを確かめる" },
  "戻り値": "なし。違えば assert で止まる"
}
*/
void test_position_key_ignores_ply() {
    const Position start = Position::startpos();
    const std::string sfen = start.to_sfen();
    const std::size_t last_space = sfen.rfind(' ');
    assert(last_space != std::string::npos);
    const Position later = Position::from_sfen(sfen.substr(0, last_space) + " 57");
    assert(position_key(start) == position_key(later));
    assert(position_key(start) != sfen);
}

/*
{
  "責務": { "test_material_evaluator_output": "代用評価器の事前確率の合計と価値の範囲を確かめる" },
  "戻り値": "なし"
}
*/
void test_material_evaluator_output() {
    const Position start = Position::startpos();
    const std::vector<Move> moves = generate_legal_moves(start);
    MaterialPolicyValueEvaluator evaluator(1000);
    const PolicyValueOutput output = evaluator.evaluate(start, moves);
    assert(output.priors.size() == moves.size());
    double total = 0.0;
    for (const double prior : output.priors) {
        total += prior;
    }
    assert(std::fabs(total - 1.0) < 1e-9);
    assert(output.value >= -1.0 && output.value <= 1.0);
    // 初期局面は駒の価値が双方で等しいため、価値は 0 になる
    assert(std::fabs(output.value) < 1e-9);

    bool rejected = false;
    try {
        (void)MaterialPolicyValueEvaluator(0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": { "test_search_respects_budget_and_returns_legal_move": "固定 NN eval 回数の予算で止まり、合法手を返すことを確かめる" },
  "戻り値": "なし"
}
*/
void test_search_respects_budget_and_returns_legal_move() {
    const Position start = Position::startpos();
    GraphSearchBudget budget;
    budget.max_evals = 300;
    budget.max_simulations = 100000;
    GraphSearchConfig config;
    config.sharing = SharingMode::Graph;
    MaterialPolicyValueEvaluator evaluator(1000);
    const GraphSearchResult result = run_graph_search(start, budget, config, evaluator);
    assert(result.has_move);
    assert(is_legal_move(start, result.best_move));
    assert(result.stats.evals <= budget.max_evals);
    assert(result.stop == "eval_limit" || result.stop == "simulation_limit");
    assert(result.stats.nodes >= 1);
    assert(result.root_value >= -1.0 && result.root_value <= 1.0);
}

/*
{
  "責務": { "test_search_is_deterministic": "同じ局面・予算・評価器なら同じ結果になることを確かめる" },
  "戻り値": "なし"
}
*/
void test_search_is_deterministic() {
    const Position start = Position::startpos();
    GraphSearchBudget budget;
    budget.max_evals = 200;
    budget.max_simulations = 2000;
    GraphSearchConfig config;
    MaterialPolicyValueEvaluator first(1000);
    MaterialPolicyValueEvaluator second(1000);
    const GraphSearchResult a = run_graph_search(start, budget, config, first);
    const GraphSearchResult b = run_graph_search(start, budget, config, second);
    assert(same_move(a.best_move, b.best_move));
    assert(a.stats.simulations == b.stats.simulations);
    assert(a.stats.evals == b.stats.evals);
    assert(a.stats.transposition_hits == b.stats.transposition_hits);
    assert(a.stop == b.stop);
}

/*
{
  "責務": { "test_graph_shares_transpositions": "DAG 版が同一局面を共有し、再評価を省くことを確かめる" },
  "戻り値": "なし"
}
*/
void test_graph_shares_transpositions() {
    const Position start = Position::startpos();
    GraphSearchBudget budget;
    budget.max_evals = 100000;
    budget.max_simulations = 3000;
    GraphSearchConfig graph_config;
    graph_config.sharing = SharingMode::Graph;
    GraphSearchConfig tree_config;
    tree_config.sharing = SharingMode::Tree;
    MaterialPolicyValueEvaluator graph_eval(1000);
    MaterialPolicyValueEvaluator tree_eval(1000);
    const GraphSearchResult graph = run_graph_search(start, budget, graph_config, graph_eval);
    const GraphSearchResult tree = run_graph_search(start, budget, tree_config, tree_eval);
    // 木版は共有しないため、共有の計数は 0 になる
    assert(tree.stats.transposition_hits == 0);
    // 初期局面からは手順の違いで同一局面に戻るため、DAG 版では共有が起きる
    assert(graph.stats.transposition_hits > 0);
    // 終端のない局面では、評価回数は格納したノード数と一致する（両版とも）
    assert(graph.stats.nodes == graph.stats.evals);
    assert(tree.stats.nodes == tree.stats.evals);
}

/*
{
  "責務": { "test_invalid_arguments_throw": "予算と定数の不正な値を拒否することを確かめる" },
  "戻り値": "なし"
}
*/
void test_invalid_arguments_throw() {
    const Position start = Position::startpos();
    MaterialPolicyValueEvaluator evaluator(1000);
    GraphSearchConfig config;

    GraphSearchBudget zero_evals;
    zero_evals.max_evals = 0;
    zero_evals.max_simulations = 10;
    bool rejected = false;
    try {
        (void)run_graph_search(start, zero_evals, config, evaluator);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    GraphSearchBudget budget;
    budget.max_evals = 10;
    budget.max_simulations = 10;
    GraphSearchConfig bad_config;
    bad_config.c_puct = std::nan("");
    rejected = false;
    try {
        (void)run_graph_search(start, budget, bad_config, evaluator);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": { "test_compare_sharing_records_evidence": "A/B 判定が局面ごとの一致と棄却の証拠を一貫して残すことを確かめる" },
  "戻り値": "なし"
}
*/
void test_compare_sharing_records_evidence() {
    const std::vector<Position> positions{Position::startpos()};
    GraphSearchBudget budget;
    budget.max_evals = 150;
    budget.max_simulations = 1000;
    GraphSearchBudget reference;
    reference.max_evals = 600;
    reference.max_simulations = 4000;
    GraphSearchConfig config;
    const SharingVerdict verdict = compare_sharing(positions, budget, reference, config, make_material);
    assert(verdict.comparisons.size() == positions.size());

    std::size_t tree_count = 0;
    std::size_t graph_count = 0;
    std::size_t evidence_count = 0;
    for (const SharingComparison& row : verdict.comparisons) {
        const bool tree_ok =
            row.reference.has_move && row.tree.has_move && same_move(row.reference.best_move, row.tree.best_move);
        const bool graph_ok =
            row.reference.has_move && row.graph.has_move && same_move(row.reference.best_move, row.graph.best_move);
        tree_count += tree_ok ? 1 : 0;
        graph_count += graph_ok ? 1 : 0;
        if (tree_ok && !graph_ok) {
            ++evidence_count;
        }
    }
    assert(tree_count == verdict.tree_agreements);
    assert(graph_count == verdict.graph_agreements);
    assert(evidence_count == verdict.rejected_evidence.size());
    const bool expected_adopted = verdict.graph_agreements >= verdict.tree_agreements;
    assert((verdict.verdict == "adopted") == expected_adopted);
    assert(verdict.verdict == "adopted" || verdict.verdict == "rejected");

    bool rejected = false;
    try {
        (void)compare_sharing(positions, budget, budget, config, make_material);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

} // namespace

int main() {
    test_position_key_ignores_ply();
    test_material_evaluator_output();
    test_search_respects_budget_and_returns_legal_move();
    test_search_is_deterministic();
    test_graph_shares_transpositions();
    test_invalid_arguments_throw();
    test_compare_sharing_records_evidence();
    return 0;
}
