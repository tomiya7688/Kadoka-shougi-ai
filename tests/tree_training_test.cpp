#undef NDEBUG
#include "kadoka/tree/tree_training.hpp"

#include <cassert>
#include <cstddef>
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
    "make_node": "検査用の局面ノードを作る。統計は既定値とする"
  },
  "処理": [
    "識別子と局面・経路識別子を設定する"
  ],
  "引数": {
    "id": "ノード識別子"
  },
  "戻り値": [
    "検査用ノード"
  ]
}
*/
PureTreeNode make_node(std::string id) {
    PureTreeNode node{};
    node.position_identity = "pos-" + id;
    node.path_identity = "path-" + id;
    node.id = std::move(id);
    return node;
}

/*
{
  "責務": {
    "make_edge": "検査用の辺を作る。統計は既定値とする"
  },
  "処理": [
    "識別子・親子・着手を設定する"
  ],
  "引数": {
    "id": "辺識別子",
    "parent": "親ノード識別子",
    "child": "子ノード識別子",
    "move": "USI着手"
  },
  "戻り値": [
    "検査用の辺"
  ]
}
*/
PureTreeEdge make_edge(std::string id, std::string parent, std::string child, std::string move) {
    PureTreeEdge edge{};
    edge.id = std::move(id);
    edge.parent_node_id = std::move(parent);
    edge.child_node_id = std::move(child);
    edge.move_usi = std::move(move);
    return edge;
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
    tree.add_node(make_node("root"));
    tree.add_node(make_node("a"));
    tree.add_node(make_node("b"));
    tree.set_root("root");
    tree.add_edge(make_edge("ea", "root", "a", "7g7f"));
    tree.add_edge(make_edge("eb", "a", "b", "3c3d"));
    return tree;
}

/*
{
  "責務": {
    "find_node": "木からノードを識別子で探す"
  },
  "処理": [
    "一覧から一致する識別子のノードを返す"
  ],
  "引数": {
    "tree": "探索する木",
    "id": "ノード識別子"
  },
  "戻り値": [
    "見つかったノード。無ければ検査を失敗させる"
  ]
}
*/
const PureTreeNode& find_node(const PureTree& tree, const std::string& id) {
    for (const auto& node : tree.nodes()) {
        if (node.id == id) {
            return node;
        }
    }
    assert(false);
    return tree.nodes().front();
}

/*
{
  "責務": {
    "find_edge": "木から辺を識別子で探す"
  },
  "処理": [
    "一覧から一致する識別子の辺を返す"
  ],
  "引数": {
    "tree": "探索する木",
    "id": "辺識別子"
  },
  "戻り値": [
    "見つかった辺。無ければ検査を失敗させる"
  ]
}
*/
const PureTreeEdge& find_edge(const PureTree& tree, const std::string& id) {
    for (const auto& edge : tree.edges()) {
        if (edge.id == id) {
            return edge;
        }
    }
    assert(false);
    return tree.edges().front();
}

/*
{
  "責務": {
    "single_step_game": "1手だけの対局を作る"
  },
  "処理": [
    "対局識別子・データセット・出所・辺と結果を設定する"
  ],
  "引数": {
    "game_id": "対局識別子",
    "dataset_id": "データセット識別子",
    "source": "出所",
    "edge": "辺識別子",
    "outcome": "結果",
    "value": "評価値"
  },
  "戻り値": [
    "1手の対局"
  ]
}
*/
TrainingGame single_step_game(std::string game_id, std::string dataset_id, TreeSource source, std::string edge,
                              TreeOutcome outcome, double value) {
    TrainingGame game{};
    game.game_id = std::move(game_id);
    game.dataset_id = std::move(dataset_id);
    game.source = source;
    game.steps.push_back(TrainingStep{std::move(edge), outcome, value});
    return game;
}

/*
{
  "責務": {
    "applies_stats_to_edge_and_child_by_source": "1手の加算が辺と子ノードの全体・出所別統計へ入ることを確認する"
  },
  "処理": [
    "出所 self の勝ちを1手加算する",
    "辺と子ノードの全体統計と self の出所別統計を確認する",
    "他の出所と根ノードには加算されないことを確認する"
  ],
  "戻り値": []
}
*/
void applies_stats_to_edge_and_child_by_source() {
    const PureTree base = make_base_tree();
    const auto result = apply_training_games(
        base, TrainingLedger{}, {single_step_game("g1", "d1", TreeSource::self, "ea", TreeOutcome::win, 0.5)});

    assert(result.applied_games == 1);
    assert(result.skipped_duplicates == 0);

    const auto& child = find_node(result.tree, "a");
    assert(child.visits == 1 && child.wins == 1 && child.losses == 0 && child.draws == 0);
    assert(child.mean_value == 0.5);
    const auto& self_stats = child.source_stats[static_cast<std::size_t>(TreeSource::self)];
    assert(self_stats.visits == 1 && self_stats.wins == 1 && self_stats.losses == 0);
    assert(self_stats.value_sum == 0.5);
    assert(child.source_stats[static_cast<std::size_t>(TreeSource::league)].visits == 0);

    const auto& edge = find_edge(result.tree, "ea");
    assert(edge.visits == 1 && edge.wins == 1);
    assert(edge.source_stats[static_cast<std::size_t>(TreeSource::self)].visits == 1);

    const auto& root = find_node(result.tree, "root");
    assert(root.visits == 0);
    assert(find_node(result.tree, "b").visits == 0);
}

/*
{
  "責務": {
    "running_mean_is_weighted_by_visits": "平均評価値が訪問回数で重み付けされることを確認する"
  },
  "処理": [
    "同じ辺へ評価値 1.0 と 0.0 の2局を別々に加算する",
    "子ノードの平均が 0.5 になり、引分けが全体統計だけに入ることを確認する"
  ],
  "戻り値": []
}
*/
void running_mean_is_weighted_by_visits() {
    const PureTree base = make_base_tree();
    const std::vector<TrainingGame> games = {
        single_step_game("g1", "d1", TreeSource::league, "ea", TreeOutcome::win, 1.0),
        single_step_game("g2", "d1", TreeSource::league, "ea", TreeOutcome::draw, 0.0),
    };
    const auto result = apply_training_games(base, TrainingLedger{}, games);

    const auto& child = find_node(result.tree, "a");
    assert(child.visits == 2 && child.wins == 1 && child.draws == 1);
    assert(child.mean_value == 0.5);
    const auto& league = child.source_stats[static_cast<std::size_t>(TreeSource::league)];
    assert(league.visits == 2 && league.wins == 1 && league.losses == 0 && league.value_sum == 1.0);
}

/*
{
  "責務": {
    "multi_step_path_updates_each_node": "2手の手順で各子ノードが順に加算されることを確認する"
  },
  "処理": [
    "root->a->b の2手を1局として加算する",
    "子ノード a と b がそれぞれ1回ずつ加算され、根は変わらないことを確認する"
  ],
  "戻り値": []
}
*/
void multi_step_path_updates_each_node() {
    const PureTree base = make_base_tree();
    TrainingGame game{};
    game.game_id = "g1";
    game.dataset_id = "d1";
    game.source = TreeSource::external;
    game.steps = {TrainingStep{"ea", TreeOutcome::loss, -0.25}, TrainingStep{"eb", TreeOutcome::win, 0.75}};
    const auto result = apply_training_games(base, TrainingLedger{}, {game});

    assert(find_node(result.tree, "a").losses == 1);
    assert(find_node(result.tree, "b").wins == 1);
    assert(find_node(result.tree, "b").mean_value == 0.75);
    assert(find_node(result.tree, "root").visits == 0);
    assert(find_edge(result.tree, "eb").source_stats[static_cast<std::size_t>(TreeSource::external)].visits == 1);
}

/*
{
  "責務": {
    "duplicate_game_is_skipped_once_applied": "同じ (game_id, dataset_id) の組を二重加算しないことを確認する"
  },
  "処理": [
    "対局を加算し、その履歴で同じ対局を再度加算する",
    "2回目は飛ばされ、木が変わらないことを確認する",
    "同じ game_id でも dataset_id が違えば加算されることを確認する"
  ],
  "戻り値": []
}
*/
void duplicate_game_is_skipped_once_applied() {
    const PureTree base = make_base_tree();
    const auto game = single_step_game("g1", "d1", TreeSource::self, "ea", TreeOutcome::win, 0.5);
    const auto first = apply_training_games(base, TrainingLedger{}, {game});
    const std::string first_bytes = serialize_pure_tree(first.tree);

    const auto second = apply_training_games(first.tree, first.ledger, {game});
    assert(second.applied_games == 0);
    assert(second.skipped_duplicates == 1);
    assert(serialize_pure_tree(second.tree) == first_bytes);

    const auto other_dataset = apply_training_games(
        first.tree, first.ledger, {single_step_game("g1", "d2", TreeSource::self, "ea", TreeOutcome::win, 0.5)});
    assert(other_dataset.applied_games == 1);
    assert(find_node(other_dataset.tree, "a").visits == 2);
}

/*
{
  "責務": {
    "duplicate_inside_one_batch_is_counted_once": "同じ呼び出し内の重複も1回だけ加算することを確認する"
  },
  "処理": [
    "同じ対局を2回含む一覧を1回の呼び出しで加算する",
    "加算は1回、飛ばしは1回になることを確認する"
  ],
  "戻り値": []
}
*/
void duplicate_inside_one_batch_is_counted_once() {
    const PureTree base = make_base_tree();
    const auto game = single_step_game("g1", "d1", TreeSource::self, "ea", TreeOutcome::win, 0.5);
    const auto result = apply_training_games(base, TrainingLedger{}, {game, game});
    assert(result.applied_games == 1);
    assert(result.skipped_duplicates == 1);
    assert(find_node(result.tree, "a").visits == 1);
}

/*
{
  "責務": {
    "invalid_games_leave_input_unchanged": "不正な対局で例外になり、入力の木と履歴が変わらないことを確認する"
  },
  "処理": [
    "未知の辺・連続しない手順・範囲外の評価値・空の手順・空の識別子・範囲外の出所を与える",
    "いずれも std::invalid_argument になり、入力の木の直列化結果が変わらないことを確認する"
  ],
  "戻り値": []
}
*/
void invalid_games_leave_input_unchanged() {
    const PureTree base = make_base_tree();
    const std::string before = serialize_pure_tree(base);
    const TrainingLedger ledger{};

    expect_invalid([&] {
        static_cast<void>(apply_training_games(
            base, ledger, {single_step_game("g1", "d1", TreeSource::self, "missing", TreeOutcome::win, 0.0)}));
    });
    expect_invalid([&] {
        TrainingGame game{};
        game.game_id = "g1";
        game.dataset_id = "d1";
        game.steps = {TrainingStep{"eb", TreeOutcome::win, 0.0}};
        static_cast<void>(apply_training_games(base, ledger, {game}));
    });
    expect_invalid([&] {
        static_cast<void>(apply_training_games(
            base, ledger, {single_step_game("g1", "d1", TreeSource::self, "ea", TreeOutcome::win, 1.5)}));
    });
    expect_invalid([&] {
        TrainingGame game{};
        game.game_id = "g1";
        game.dataset_id = "d1";
        static_cast<void>(apply_training_games(base, ledger, {game}));
    });
    expect_invalid([&] {
        static_cast<void>(apply_training_games(
            base, ledger, {single_step_game("", "d1", TreeSource::self, "ea", TreeOutcome::win, 0.0)}));
    });
    expect_invalid([&] {
        static_cast<void>(apply_training_games(
            base, ledger, {single_step_game("g1", "", TreeSource::self, "ea", TreeOutcome::win, 0.0)}));
    });
    expect_invalid([&] {
        static_cast<void>(apply_training_games(
            base, ledger,
            {single_step_game("g1", "d1", static_cast<TreeSource>(kTreeSourceCount), "ea", TreeOutcome::win, 0.0)}));
    });
    assert(serialize_pure_tree(base) == before);
}

/*
{
  "責務": {
    "empty_tree_needs_root_only_for_games": "空木は対局がなければそのまま返し、対局があれば拒否することを確認する"
  },
  "処理": [
    "対局なしで空木を加算すると空木のまま返ることを確認する",
    "対局ありの加算は std::invalid_argument になることを確認する"
  ],
  "戻り値": []
}
*/
void empty_tree_needs_root_only_for_games() {
    const auto unchanged = apply_training_games(PureTree::empty(), TrainingLedger{}, {});
    assert(unchanged.tree.nodes().empty());
    assert(!unchanged.tree.root_node_id().has_value());

    expect_invalid([] {
        static_cast<void>(
            apply_training_games(PureTree::empty(), TrainingLedger{},
                                 {single_step_game("g1", "d1", TreeSource::self, "ea", TreeOutcome::win, 0.0)}));
    });
}

/*
{
  "責務": {
    "result_round_trips_through_pure_tree_format": "加算後の木が Pure Tree 形式で保存・再読込できることを確認する"
  },
  "処理": [
    "対局を加算した木を直列化し、再読込した結果が同じ直列化結果になることを確認する"
  ],
  "戻り値": []
}
*/
void result_round_trips_through_pure_tree_format() {
    const PureTree base = make_base_tree();
    const auto result = apply_training_games(
        base, TrainingLedger{}, {single_step_game("g1", "d1", TreeSource::human, "ea", TreeOutcome::win, 0.5)});
    const std::string bytes = serialize_pure_tree(result.tree);
    const PureTree reloaded = deserialize_pure_tree(bytes);
    assert(serialize_pure_tree(reloaded) == bytes);
}

} /* namespace */

int main() {
    applies_stats_to_edge_and_child_by_source();
    running_mean_is_weighted_by_visits();
    multi_step_path_updates_each_node();
    duplicate_game_is_skipped_once_applied();
    duplicate_inside_one_batch_is_counted_once();
    invalid_games_leave_input_unchanged();
    empty_tree_needs_root_only_for_games();
    result_round_trips_through_pure_tree_format();
    return 0;
}
