#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree_strategy/pure_tree_binding.hpp"

#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::tree::PureTreeEdge;
using kadoka::tree_strategy::ChildStats;
using kadoka::tree_strategy::edge_to_child_stats;
using kadoka::tree_strategy::EdgePriorFunction;
using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_strategy::select_edge_index;
using kadoka::tree_strategy::UctStrategy;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_edge: 検査用の Pure Tree 辺を作る],
//   処理: [1: 識別子と統計を設定する],
//   引数: [id: 辺識別子] [visits: 訪問回数] [mean_value: 平均評価値],
//   戻り値: [edge: 作った辺],
//   副作用: [なし],
//   エラー: [なし]
// }
PureTreeEdge make_edge(const std::string& id, const std::uint64_t visits, const double mean_value) {
    PureTreeEdge edge;
    edge.id = id;
    edge.parent_node_id = "root";
    edge.child_node_id = "child_" + id;
    edge.move_usi = "7g7f";
    edge.visits = visits;
    edge.mean_value = mean_value;
    return edge;
}

// {
//   責務: [test_edge_to_child_stats_maps_visits_and_value: 辺の統計が子統計へ正しく写ることを確かめる],
//   処理: [1: 訪問回数・価値の合計・事前確率を確かめる] [2: 不正な入力が拒否されることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_edge_to_child_stats_maps_visits_and_value() {
    const ChildStats child = edge_to_child_stats(make_edge("a", 4, 0.5), 0.25);
    require(child.visits == 4, "visits must be copied");
    require(std::abs(child.value_sum - 2.0) < 1e-12, "value_sum must be mean_value * visits");
    require(child.prior == 0.25, "prior must be copied");

    const ChildStats unvisited = edge_to_child_stats(make_edge("b", 0, 0.0), 0.0);
    require(unvisited.visits == 0 && unvisited.value_sum == 0.0, "unvisited edge must map to zero stats");

    bool threw = false;
    try {
        static_cast<void>(edge_to_child_stats(
            make_edge("c", static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) + 1, 0.0), 0.0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "visits beyond uint32 must be rejected, not truncated");

    threw = false;
    try {
        static_cast<void>(edge_to_child_stats(make_edge("d", 1, std::numeric_limits<double>::quiet_NaN()), 0.0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "non-finite mean_value must be rejected");

    threw = false;
    try {
        static_cast<void>(edge_to_child_stats(make_edge("e", 1, 0.0), -0.1));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "negative prior must be rejected");
}

// {
//   責務: [test_uct_selects_unvisited_then_first_tie: UCT の辺選択が未訪問を優先し、同点は先の添字を選ぶことを確かめる],
//   処理: [1: 未訪問の辺が選ばれることを確かめる] [2: 同点の辺では先の添字が選ばれることを確かめる] [3: 候補が無ければ nullopt を返すことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_uct_selects_unvisited_then_first_tie() {
    const UctStrategy uct(1.0);
    const std::vector<PureTreeEdge> edges = {
        make_edge("x", 5, 0.9),
        make_edge("y", 0, 0.0),
        make_edge("z", 5, 0.9),
    };
    const auto chosen = select_edge_index(uct, edges, nullptr);
    require(chosen.has_value() && *chosen == 1, "UCT must prefer the unvisited edge");

    const std::vector<PureTreeEdge> tied = {
        make_edge("p", 3, 0.2),
        make_edge("q", 3, 0.2),
    };
    const auto first = select_edge_index(uct, tied, nullptr);
    require(first.has_value() && *first == 0, "ties must choose the earlier index");

    const std::vector<PureTreeEdge> none;
    require(!select_edge_index(uct, none, nullptr).has_value(), "no candidates must give nullopt");
}

// {
//   責務: [test_puct_uses_prior_hook: PUCT の事前確率の差し込み口が選択に効くことを確かめる],
//   処理: [1: 統計が同じ辺のうち事前確率の高い辺が選ばれることを確かめる] [2: 事前確率関数が無い時は全辺 0 として扱われることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_puct_uses_prior_hook() {
    const PuctStrategy puct(1.0);
    const std::vector<PureTreeEdge> edges = {
        make_edge("low", 2, 0.1),
        make_edge("high", 2, 0.1),
    };
    const EdgePriorFunction prior_of = [](const PureTreeEdge& edge) { return edge.id == "high" ? 0.8 : 0.2; };
    const auto chosen = select_edge_index(puct, edges, prior_of);
    require(chosen.has_value() && *chosen == 1, "PUCT must prefer the edge with the higher prior");

    // 事前確率関数が空でも、PUCT は 0 の事前確率で動き、例外にならない。
    const auto zero_prior = select_edge_index(puct, edges, nullptr);
    require(zero_prior.has_value() && *zero_prior == 0, "empty prior function must act as prior 0");
}

// {
//   責務: [test_binding_matches_direct_child_selection: 辺経由の選択が子統計を直接渡した選択と一致することを確かめる],
//   処理: [1: 同じ統計を辺と子統計の両方で与える] [2: 選ばれる添字が一致することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_binding_matches_direct_child_selection() {
    const UctStrategy uct(1.4142135623730951);
    const std::vector<PureTreeEdge> edges = {
        make_edge("a", 10, 0.3),
        make_edge("b", 4, 0.5),
        make_edge("c", 1, -0.2),
    };
    const std::vector<ChildStats> children = {
        ChildStats{10, 3.0, 0.0},
        ChildStats{4, 2.0, 0.0},
        ChildStats{1, -0.2, 0.0},
    };
    const auto via_edges = select_edge_index(uct, edges, nullptr);
    const auto direct = uct.select_child(children);
    require(via_edges == direct, "binding must choose the same child as the direct call");
}

} // namespace

int main() {
    try {
        test_edge_to_child_stats_maps_visits_and_value();
        test_uct_selects_unvisited_then_first_tie();
        test_puct_uses_prior_hook();
        test_binding_matches_direct_child_selection();
    } catch (const std::exception& error) {
        std::cerr << "tree_strategy_pure_tree_binding_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "tree_strategy_pure_tree_binding_test passed\n";
    return 0;
}
