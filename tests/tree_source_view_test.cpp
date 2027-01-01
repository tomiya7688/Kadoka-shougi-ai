#undef NDEBUG
#include "kadoka/tree/source_view.hpp"
#include "kadoka/tree/tree_training.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi::tree;

namespace {

/*
{
  "責務": {
    "expect_invalid": "例外が std::invalid_argument として送出されることを確認する"
  },
  "処理": [
    "関数を実行し、std::invalid_argument が送出されたかを記録する",
    "送出されなければ検査を失敗させる"
  ],
  "引数": {
    "action": "実行する処理"
  },
  "戻り値": []
}
*/
template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": {
    "make_base_tree": "root -> a -> b の検査用の木を作る"
  },
  "処理": [
    "ノード root・a・b と辺 ea（root->a）・eb（a->b）を追加する",
    "根を root に設定する"
  ],
  "戻り値": [
    "検査用の木"
  ]
}
*/
PureTree make_base_tree() {
    PureTree tree = PureTree::empty();
    for (const char* id : {"root", "a", "b"}) {
        PureTreeNode node{};
        node.id = id;
        node.position_identity = std::string("pos-") + id;
        node.path_identity = std::string("path-") + id;
        tree.add_node(std::move(node));
    }
    tree.set_root("root");
    PureTreeEdge ea{};
    ea.id = "ea";
    ea.parent_node_id = "root";
    ea.child_node_id = "a";
    ea.move_usi = "7g7f";
    tree.add_edge(std::move(ea));
    PureTreeEdge eb{};
    eb.id = "eb";
    eb.parent_node_id = "a";
    eb.child_node_id = "b";
    eb.move_usi = "3c3d";
    tree.add_edge(std::move(eb));
    return tree;
}

/*
{
  "責務": {
    "single_step_game": "辺1本だけを含む対局を作る"
  },
  "処理": [
    "対局の識別子・出所・手順（1手）を設定する"
  ],
  "引数": {
    "game_id": "対局識別子",
    "source": "出所",
    "edge_id": "辺識別子",
    "outcome": "その手を選んだ側の結果",
    "value": "評価値"
  },
  "戻り値": [
    "検査用の対局"
  ]
}
*/
TrainingGame single_step_game(std::string game_id, TreeSource source, std::string edge_id, TreeOutcome outcome,
                              double value) {
    TrainingGame game{};
    game.game_id = std::move(game_id);
    game.dataset_id = "dataset-1";
    game.source = source;
    game.steps.push_back(TrainingStep{std::move(edge_id), outcome, value});
    return game;
}

/*
{
  "責務": {
    "find_weighted": "重み付き統計の一覧から辺識別子で1件を探す"
  },
  "処理": [
    "識別子が一致する要素を返す。無ければ検査を失敗させる"
  ],
  "引数": {
    "view": "重み付き統計の一覧",
    "edge_id": "辺識別子"
  },
  "戻り値": [
    "一致した統計"
  ]
}
*/
const WeightedEdgeStats& find_weighted(const std::vector<WeightedEdgeStats>& view, const std::string& edge_id) {
    for (const WeightedEdgeStats& stats : view) {
        if (stats.edge_id == edge_id) {
            return stats;
        }
    }
    assert(false);
    return view.front();
}

/*
{
  "責務": {
    "source_index": "出所を重み表・統計表の添字へ変換する"
  },
  "処理": [
    "TreeSource を std::size_t へ変換する"
  ],
  "引数": {
    "source": "出所"
  },
  "戻り値": [
    "添字"
  ]
}
*/
std::size_t source_index(TreeSource source) {
    return static_cast<std::size_t>(source);
}

/*
{
  "責務": {
    "make_mixed_tree": "出所の異なる2局を加算した検査用の木を作る"
  },
  "処理": [
    "self は ea に勝ち・評価 0.5 を、league は ea に負け・評価 -0.5 を1回ずつ加算する"
  ],
  "戻り値": [
    "検査用の木"
  ]
}
*/
PureTree make_mixed_tree() {
    const TrainingApplyResult result =
        apply_training_games(make_base_tree(), TrainingLedger{},
                             {single_step_game("g1", TreeSource::self, "ea", TreeOutcome::win, 0.5),
                              single_step_game("g2", TreeSource::league, "ea", TreeOutcome::loss, -0.5)});
    return result.tree;
}

// 空の重みでは全辺が0になる。self だけの重みは self の統計と一致することを確かめる。
void self_only_weights_match_self_stats() {
    const PureTree tree = make_mixed_tree();
    SourceWeights weights{};
    weights[source_index(TreeSource::self)] = 1.0;
    const auto view = build_weighted_edge_view(tree, weights);

    assert(view.size() == 2);
    const WeightedEdgeStats& ea = find_weighted(view, "ea");
    assert(ea.weighted_visits == 1.0);
    assert(ea.weighted_wins == 1.0);
    assert(ea.weighted_losses == 0.0);
    assert(ea.weighted_value_sum == 0.5);
    assert(ea.weighted_mean_value == 0.5);

    const WeightedEdgeStats& eb = find_weighted(view, "eb");
    assert(eb.weighted_visits == 0.0);
    assert(eb.weighted_mean_value == 0.0);
}

// 同じ木に対して異なる重みを与えると、別の平均が得られる。木は変わらない。
void different_weights_give_different_views_without_mutating_tree() {
    const PureTree tree = make_mixed_tree();
    const std::string before = serialize_pure_tree(tree);

    SourceWeights self_only{};
    self_only[source_index(TreeSource::self)] = 1.0;
    SourceWeights league_only{};
    league_only[source_index(TreeSource::league)] = 1.0;
    SourceWeights both{};
    both[source_index(TreeSource::self)] = 1.0;
    both[source_index(TreeSource::league)] = 1.0;

    const auto self_view = build_weighted_edge_view(tree, self_only);
    const auto league_view = build_weighted_edge_view(tree, league_only);
    const auto both_view = build_weighted_edge_view(tree, both);

    assert(find_weighted(self_view, "ea").weighted_mean_value == 0.5);
    assert(find_weighted(league_view, "ea").weighted_mean_value == -0.5);
    assert(find_weighted(league_view, "ea").weighted_losses == 1.0);
    // 合算では訪問2、評価値の合計0、平均0。
    assert(find_weighted(both_view, "ea").weighted_visits == 2.0);
    assert(find_weighted(both_view, "ea").weighted_value_sum == 0.0);
    assert(find_weighted(both_view, "ea").weighted_mean_value == 0.0);

    assert(serialize_pure_tree(tree) == before);
}

// 重みを掛けた値の比率が平均になることを、非整数の重みで確かめる。
void weighted_mean_is_ratio_of_weighted_sums() {
    const PureTree tree = make_mixed_tree();
    SourceWeights weights{};
    weights[source_index(TreeSource::self)] = 0.25;
    weights[source_index(TreeSource::league)] = 0.75;
    const auto view = build_weighted_edge_view(tree, weights);

    const WeightedEdgeStats& ea = find_weighted(view, "ea");
    // 訪問は 0.25 * 1 + 0.75 * 1 = 1、評価値の合計は 0.25 * 0.5 + 0.75 * (-0.5) = -0.25。
    assert(std::fabs(ea.weighted_visits - 1.0) < 1e-12);
    assert(std::fabs(ea.weighted_value_sum + 0.25) < 1e-12);
    assert(std::fabs(ea.weighted_mean_value + 0.25) < 1e-12);
}

// 空木では空の一覧を返す。
void empty_tree_gives_empty_view() {
    SourceWeights weights{};
    weights[source_index(TreeSource::self)] = 1.0;
    assert(build_weighted_edge_view(PureTree::empty(), weights).empty());
}

// 負・非有限・全て0の重みは拒否する。
void invalid_weights_are_rejected() {
    const PureTree tree = make_mixed_tree();

    SourceWeights negative{};
    negative[source_index(TreeSource::self)] = -0.1;
    negative[source_index(TreeSource::league)] = 1.0;
    expect_invalid([&] { static_cast<void>(build_weighted_edge_view(tree, negative)); });

    SourceWeights not_finite{};
    not_finite[source_index(TreeSource::self)] = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { static_cast<void>(build_weighted_edge_view(tree, not_finite)); });

    SourceWeights infinite{};
    infinite[source_index(TreeSource::external)] = std::numeric_limits<double>::infinity();
    expect_invalid([&] { static_cast<void>(build_weighted_edge_view(tree, infinite)); });

    expect_invalid([&] { static_cast<void>(build_weighted_edge_view(tree, SourceWeights{})); });
}

} /* namespace */

int main() {
    self_only_weights_match_self_stats();
    different_weights_give_different_views_without_mutating_tree();
    weighted_mean_is_ratio_of_weighted_sums();
    empty_tree_gives_empty_view();
    invalid_weights_are_rejected();
    return 0;
}
