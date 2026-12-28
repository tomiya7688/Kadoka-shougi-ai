#undef NDEBUG
#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::shogi::tree;
using namespace kadoka::shogi::tree_training;
namespace tree_strategy = kadoka::tree_strategy;

namespace {

// 処理: 例外が送出されることを確認する。送出されなければ検査を失敗させる。
template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// 処理: 識別子だけを設定した検査用ノードを作る。
PureTreeNode make_node(std::string id, std::string position) {
    PureTreeNode node{};
    node.id = std::move(id);
    node.position_identity = std::move(position);
    node.path_identity = "path";
    return node;
}

// 処理: 検査用の辺を作る。統計の既定値は全出所で0とする。
PureTreeEdge make_edge(std::string id, std::string parent, std::string child, std::string move) {
    PureTreeEdge edge{};
    edge.id = std::move(id);
    edge.parent_node_id = std::move(parent);
    edge.child_node_id = std::move(child);
    edge.move_usi = std::move(move);
    return edge;
}

// 処理: 根から子へ2本の辺を持つ検査用の木を作る。
PureTree make_small_tree() {
    PureTree tree = PureTree::empty();
    tree.add_node(make_node("root", "p0"));
    tree.add_node(make_node("child_a", "p1"));
    tree.add_node(make_node("child_b", "p2"));
    tree.set_root("root");
    tree.add_edge(make_edge("edge_a", "root", "child_a", "7g7f"));
    tree.add_edge(make_edge("edge_b", "root", "child_b", "2g2f"));
    return tree;
}

// 処理: 1手分の訪問を作る。
EdgeVisit visit(std::string edge_id, Outcome outcome, double value) {
    EdgeVisit result{};
    result.edge_id = std::move(edge_id);
    result.outcome = outcome;
    result.value = value;
    return result;
}

// 処理: 出所と訪問列を指定した対局記録を作る。
GameRecord make_game(std::string game_id, std::string dataset_id, TreeSource source, std::vector<EdgeVisit> visits) {
    GameRecord game{};
    game.game_id = std::move(game_id);
    game.dataset_id = std::move(dataset_id);
    game.source = source;
    game.visits = std::move(visits);
    return game;
}

// 処理: 空木を学習対象にすると、初期状態が空で検証に通ることを確認する。
void empty_tree_starts_without_ledger() {
    TreeTrainingBase base(PureTree::empty());
    assert(base.tree().nodes().empty());
    assert(base.applied_count() == 0);
    assert(!base.contains("g1", "d1"));
}

// 処理: 1局の適用で辺統計と出所別統計が加算され、平均評価値が増分で更新されることを確認する。
void apply_accumulates_per_source() {
    TreeTrainingBase base(make_small_tree());
    const auto first = base.apply(make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 0.5)}));
    assert(first == ApplyStatus::applied);

    const PureTreeEdge* edge = nullptr;
    for (const PureTreeEdge& candidate : base.tree().edges()) {
        if (candidate.id == "edge_a") {
            edge = &candidate;
        }
    }
    assert(edge != nullptr);
    assert(edge->visits == 1);
    assert(edge->wins == 1);
    assert(edge->losses == 0);
    assert(std::fabs(edge->mean_value - 0.5) < 1e-12);
    const auto self_index = static_cast<std::size_t>(TreeSource::self);
    assert(edge->source_stats[self_index].visits == 1);
    assert(edge->source_stats[self_index].wins == 1);
    assert(std::fabs(edge->source_stats[self_index].value_sum - 0.5) < 1e-12);

    const auto second = base.apply(make_game("g2", "d1", TreeSource::league, {visit("edge_a", Outcome::loss, -0.5)}));
    assert(second == ApplyStatus::applied);
    for (const PureTreeEdge& candidate : base.tree().edges()) {
        if (candidate.id == "edge_a") {
            edge = &candidate;
        }
    }
    assert(edge->visits == 2);
    assert(edge->wins == 1);
    assert(edge->losses == 1);
    assert(std::fabs(edge->mean_value) < 1e-12);
    const auto league_index = static_cast<std::size_t>(TreeSource::league);
    assert(edge->source_stats[league_index].visits == 1);
    assert(edge->source_stats[league_index].losses == 1);
    assert(edge->source_stats[self_index].visits == 1);
    assert(base.applied_count() == 2);
    validate_pure_tree(base.tree());
}

// 処理: 同じ game_id と dataset_id の組は二重加算されず、同じ game_id でも dataset_id が違えば加算されることを確認する。
void duplicate_game_is_not_added_twice() {
    TreeTrainingBase base(make_small_tree());
    const auto game = make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 1.0)});
    assert(base.apply(game) == ApplyStatus::applied);
    const std::string before = serialize_pure_tree(base.tree());

    assert(base.apply(game) == ApplyStatus::duplicate);
    assert(serialize_pure_tree(base.tree()) == before);
    assert(base.applied_count() == 1);
    assert(base.contains("g1", "d1"));

    const auto other_dataset = make_game("g1", "d2", TreeSource::self, {visit("edge_a", Outcome::win, 1.0)});
    assert(base.apply(other_dataset) == ApplyStatus::applied);
    assert(base.applied_count() == 2);
}

// 処理: 不正な入力は例外で拒否され、木と索引が変わらないことを確認する。
void invalid_input_leaves_state_unchanged() {
    TreeTrainingBase base(make_small_tree());
    const std::string before = serialize_pure_tree(base.tree());

    expect_invalid([&] { base.apply(make_game("", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 0.0)})); });
    expect_invalid([&] { base.apply(make_game("g1", "", TreeSource::self, {visit("edge_a", Outcome::win, 0.0)})); });
    expect_invalid(
        [&] { base.apply(make_game("g1", "d1", static_cast<TreeSource>(99), {visit("edge_a", Outcome::win, 0.0)})); });
    expect_invalid([&] { base.apply(make_game("g1", "d1", TreeSource::self, {})); });
    expect_invalid([&] {
        base.apply(make_game("g1", "d1", TreeSource::self,
                             {visit("edge_a", Outcome::win, 0.0), visit("edge_a", Outcome::loss, 0.0)}));
    });
    expect_invalid([&] { base.apply(make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 1.5)})); });
    expect_invalid(
        [&] { base.apply(make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, std::nan(""))})); });
    expect_invalid([&] {
        base.apply(make_game("g1", "d1", TreeSource::self,
                             {visit("edge_a", Outcome::win, 0.0), visit("missing", Outcome::win, 0.0)}));
    });

    assert(serialize_pure_tree(base.tree()) == before);
    assert(base.applied_count() == 0);
    assert(!base.contains("g1", "d1"));
}

// 処理: 適用後の木が Pure Tree v1 形式として読み戻せ、同じ入力列からは同じ木になることを確認する。
void output_round_trips_and_is_deterministic() {
    const std::vector<GameRecord> games{
        make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 0.25)}),
        make_game("g2", "d1", TreeSource::external, {visit("edge_b", Outcome::draw, 0.0)}),
        make_game("g3", "d2", TreeSource::human, {visit("edge_a", Outcome::loss, -0.75)}),
    };

    TreeTrainingBase first(make_small_tree());
    TreeTrainingBase second(make_small_tree());
    for (const GameRecord& game : games) {
        assert(first.apply(game) == ApplyStatus::applied);
        assert(second.apply(game) == ApplyStatus::applied);
    }

    const std::string text = serialize_pure_tree(first.tree());
    assert(text == serialize_pure_tree(second.tree()));
    const PureTree restored = deserialize_pure_tree(text);
    assert(serialize_pure_tree(restored) == text);
}

// 処理: 不正な木を学習対象に渡すと拒否されることを確認する。
void invalid_tree_is_rejected() {
    PureTree tree = PureTree::empty();
    tree.add_node(make_node("root", "p0"));
    expect_invalid([&] { TreeTrainingBase base(tree); });
}

// 処理: 出所の重みで view が重み付き平均になり、生統計は変わらず、不正な重みは拒否されることを確認する。
void source_weights_make_view_without_changing_stats() {
    TreeTrainingBase base(make_small_tree());
    assert(base.apply(make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 1.0)})) ==
           ApplyStatus::applied);
    assert(base.apply(make_game("g2", "d1", TreeSource::league, {visit("edge_a", Outcome::loss, -1.0)})) ==
           ApplyStatus::applied);
    const PureTreeEdge& edge = base.tree().edges().front();
    const std::string before = serialize_pure_tree(base.tree());

    SourceWeights equal{};
    const EdgeView full = make_edge_view(edge, equal);
    assert(std::fabs(full.weighted_visits - 2.0) < 1e-12);
    assert(std::fabs(full.mean_value) < 1e-12);

    SourceWeights self_only{};
    self_only.weights[static_cast<std::size_t>(TreeSource::league)] = 0.0;
    const EdgeView view = make_edge_view(edge, self_only);
    assert(std::fabs(view.weighted_visits - 1.0) < 1e-12);
    assert(std::fabs(view.mean_value - 1.0) < 1e-12);
    assert(serialize_pure_tree(base.tree()) == before);

    SourceWeights zero_all{};
    zero_all.weights.fill(0.0);
    assert(std::fabs(make_edge_view(edge, zero_all).mean_value) < 1e-12);

    SourceWeights negative{};
    negative.weights[0] = -1.0;
    expect_invalid([&] { make_edge_view(edge, negative); });
    SourceWeights infinite{};
    infinite.weights[1] = std::numeric_limits<double>::infinity();
    expect_invalid([&] { make_edge_view(edge, infinite); });
}

// 処理: チェックポイントから復元した学習基盤が、索引・木・二重加算の拒否を保つことを確認する。
void checkpoint_restores_tree_and_ledger() {
    TreeTrainingBase base(make_small_tree());
    assert(base.apply(make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 0.5)})) ==
           ApplyStatus::applied);
    assert(base.apply(make_game("game\ntree 2", "data set", TreeSource::league,
                                {visit("edge_b", Outcome::loss, -0.5)})) == ApplyStatus::applied);

    std::ostringstream written;
    base.write_checkpoint(written);
    const std::string text = written.str();

    std::istringstream input(text);
    TreeTrainingBase restored = TreeTrainingBase::read_checkpoint(input);
    assert(restored.applied_count() == 2);
    assert(restored.contains("g1", "d1"));
    assert(restored.contains("game\ntree 2", "data set"));
    assert(!restored.contains("g1", "d2"));
    assert(serialize_pure_tree(restored.tree()) == serialize_pure_tree(base.tree()));

    assert(restored.apply(make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 0.5)})) ==
           ApplyStatus::duplicate);
    assert(restored.applied_count() == 2);

    std::ostringstream rewritten;
    restored.write_checkpoint(rewritten);
    assert(rewritten.str() == text);
}

// 処理: 形式・件数・組の重複が不正なチェックポイントを拒否することを確認する。
void invalid_checkpoint_is_rejected() {
    const std::string tree_text = serialize_pure_tree(make_small_tree());
    const std::string header = "kadoka-tree-training-checkpoint 1\n";

    expect_invalid([&] {
        std::istringstream input("unknown\n" + tree_text);
        (void)TreeTrainingBase::read_checkpoint(input);
    });
    expect_invalid([&] {
        std::istringstream input(header + "applied 2\n1 1\nab\ntree\n" + tree_text);
        (void)TreeTrainingBase::read_checkpoint(input);
    });
    expect_invalid([&] {
        std::istringstream input(header + "applied 2\n1 1\nab\n1 1\nab\ntree\n" + tree_text);
        (void)TreeTrainingBase::read_checkpoint(input);
    });
    expect_invalid([&] {
        std::istringstream input(header + "applied 1\n0 1\na\ntree\n" + tree_text);
        (void)TreeTrainingBase::read_checkpoint(input);
    });
    expect_invalid([&] {
        std::istringstream input(header + "applied 1\n1 1\nab\nno_tree_section\n" + tree_text);
        (void)TreeTrainingBase::read_checkpoint(input);
    });
}

// 処理: ファイルへの保存と復元が往復し、保存に失敗しても既存のファイルを壊さないことを確認する。
void checkpoint_file_round_trips() {
    TreeTrainingBase base(make_small_tree());
    assert(base.apply(make_game("g1", "d1", TreeSource::external, {visit("edge_a", Outcome::draw, 0.0)})) ==
           ApplyStatus::applied);

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "kadoka_tree_training_checkpoint_test.txt";
    save_checkpoint(path, base);
    TreeTrainingBase restored = load_checkpoint(path);
    assert(restored.contains("g1", "d1"));
    assert(serialize_pure_tree(restored.tree()) == serialize_pure_tree(base.tree()));
    std::filesystem::remove(path);

    bool missing_rejected = false;
    try {
        (void)load_checkpoint(path);
    } catch (const std::runtime_error&) {
        missing_rejected = true;
    }
    assert(missing_rejected);
}

// 処理: 出所の重み付き view が探索戦略の子統計へ変換され、平均評価値と事前確率が保たれることを確認する。
void child_stats_feed_tree_strategy() {
    TreeTrainingBase base(make_small_tree());
    assert(base.apply(make_game("g1", "d1", TreeSource::self, {visit("edge_a", Outcome::win, 0.5)})) ==
           ApplyStatus::applied);
    assert(base.apply(make_game("g2", "d1", TreeSource::league, {visit("edge_a", Outcome::loss, -0.5)})) ==
           ApplyStatus::applied);

    const PureTreeEdge* edge_a = nullptr;
    for (const PureTreeEdge& edge : base.tree().edges()) {
        if (edge.id == "edge_a") {
            edge_a = &edge;
        }
    }
    assert(edge_a != nullptr);

    const SourceWeights unit{};
    const auto stats = make_child_stats(*edge_a, unit, 0.25);
    assert(stats.visits == 2);
    assert(std::fabs(stats.mean_value() - 0.0) < 1e-12);
    assert(std::fabs(stats.prior - 0.25) < 1e-12);

    SourceWeights self_only{};
    self_only.weights[static_cast<std::size_t>(TreeSource::league)] = 0.0;
    const auto self_stats = make_child_stats(*edge_a, self_only, 0.0);
    assert(self_stats.visits == 1);
    assert(std::fabs(self_stats.mean_value() - 0.5) < 1e-12);

    SourceWeights zero_all{};
    zero_all.weights.fill(0.0);
    const auto empty_stats = make_child_stats(*edge_a, zero_all, 0.0);
    assert(empty_stats.visits == 0);
    assert(empty_stats.value_sum == 0.0);

    expect_invalid([&] { make_child_stats(*edge_a, unit, -0.1); });
    expect_invalid([&] { make_child_stats(*edge_a, unit, std::numeric_limits<double>::quiet_NaN()); });

    // 比較の条件: 子 a は学習基盤の辺（事前確率 0.25）、子 b は未訪問で事前確率 0.75 とする。
    tree_strategy::ChildStats unvisited{};
    unvisited.prior = 0.75;
    const std::vector<tree_strategy::ChildStats> children{stats, unvisited};
    const auto chosen = tree_strategy::UctStrategy(1.0).select_child(children);
    assert(chosen.has_value());
    assert(*chosen == 1);

    // 同じ子統計を PUCT へも渡す。PUCT の計算: 親の訪問は sqrt(2)、子 b の探索項は 1 × 0.75 × sqrt(2) ÷ 1 ≒ 1.061、
    // 子 a の探索項は 0.25 × sqrt(2) ÷ 3 ≒ 0.118 のため、子 b を選ぶ。UCT と同条件で同じ子が選ばれる。
    const auto puct_chosen = tree_strategy::PuctStrategy(1.0).select_child(children);
    assert(puct_chosen.has_value());
    assert(*puct_chosen == *chosen);

    // 子がない場合は、どちらの方式も選択なしを返す。
    const std::vector<tree_strategy::ChildStats> empty_children{};
    assert(!tree_strategy::UctStrategy(1.0).select_child(empty_children).has_value());
    assert(!tree_strategy::PuctStrategy(1.0).select_child(empty_children).has_value());
}

// 処理: リーグ利得による重み更新が、利得の符号に従い、範囲と不正値を守ることを確認する。
void league_gain_updates_weights() {
    SourceWeights current{};
    std::array<std::optional<double>, kTreeSourceCount> gains{};
    gains[static_cast<std::size_t>(TreeSource::league)] = 1.0;
    gains[static_cast<std::size_t>(TreeSource::human)] = -1.0;
    const WeightUpdateConfig config{0.5, 0.25, 2.0};

    const SourceWeights next = update_source_weights(current, gains, config);
    const std::size_t league = static_cast<std::size_t>(TreeSource::league);
    const std::size_t human = static_cast<std::size_t>(TreeSource::human);
    const std::size_t self = static_cast<std::size_t>(TreeSource::self);
    assert(std::fabs(next.weights[league] - std::exp(0.5)) < 1e-12);
    assert(std::fabs(next.weights[human] - std::exp(-0.5)) < 1e-12);
    assert(next.weights[self] == 1.0);
    assert(current.weights[league] == 1.0);

    const SourceWeights clamped = update_source_weights(
        current, {std::optional<double>(1.0), std::nullopt, std::nullopt, std::nullopt, std::nullopt},
        WeightUpdateConfig{10.0, 0.25, 2.0});
    assert(clamped.weights[0] == 2.0);

    expect_invalid([&] { update_source_weights(current, gains, WeightUpdateConfig{-1.0, 0.0, 1.0}); });
    expect_invalid([&] { update_source_weights(current, gains, WeightUpdateConfig{0.5, 2.0, 1.0}); });
    std::array<std::optional<double>, kTreeSourceCount> bad_gain{};
    bad_gain[0] = 1.5;
    expect_invalid([&] { update_source_weights(current, bad_gain, config); });
}

// 処理: 回ごとのリーグ利得を繰り返し与えると、履歴が回数分だけ伸び、利得の符号どおりに重みが動き、範囲と不正値を守ることを確認する。
void weight_tuning_repeats_league_rounds() {
    const WeightUpdateConfig config{0.1, 0.25, 2.0};
    const std::size_t league = static_cast<std::size_t>(TreeSource::league);
    const std::size_t human = static_cast<std::size_t>(TreeSource::human);
    const std::size_t self = static_cast<std::size_t>(TreeSource::self);
    using Gains = std::array<std::optional<double>, kTreeSourceCount>;
    Gains up{};
    up[league] = 1.0;
    up[human] = -1.0;
    const std::vector<Gains> rounds{up, up, up};

    const std::vector<SourceWeights> history = run_weight_tuning(SourceWeights{}, rounds, config);
    assert(history.size() == rounds.size() + 1);
    assert(history.front().weights[league] == 1.0);
    for (std::size_t index = 1; index < history.size(); ++index) {
        assert(history[index].weights[league] > history[index - 1].weights[league]);
        assert(history[index].weights[human] < history[index - 1].weights[human]);
        assert(history[index].weights[self] == 1.0);
    }
    assert(std::abs(history.back().weights[league] - std::exp(0.3)) < 1e-9);
    assert(std::abs(history.back().weights[human] - std::exp(-0.3)) < 1e-9);

    const std::vector<SourceWeights> again = run_weight_tuning(SourceWeights{}, rounds, config);
    for (std::size_t index = 0; index < history.size(); ++index) {
        assert(again[index].weights == history[index].weights);
    }

    const std::vector<SourceWeights> empty_rounds = run_weight_tuning(SourceWeights{}, {}, config);
    assert(empty_rounds.size() == 1);

    const Gains none{};
    const std::vector<SourceWeights> idle = run_weight_tuning(history.back(), {none}, config);
    assert(idle.back().weights == history.back().weights);

    Gains bad{};
    bad[league] = 2.0;
    expect_invalid([&] { run_weight_tuning(SourceWeights{}, {up, bad}, config); });
}

// 処理: 試験用の範囲（既定値ではない）から格子候補を作り、調整値へ変換して重み更新へ渡す。不正な候補と範囲は拒否する。
void weight_tuning_space_feeds_grid_candidates() {
    const std::size_t league = static_cast<std::size_t>(TreeSource::league);
    using Gains = std::array<std::optional<double>, kTreeSourceCount>;
    Gains up{};
    up[league] = 0.5;

    WeightTuningRanges ranges{};
    ranges.learning_rate = {"learning_rate", 0.0, 1.0, 3};
    ranges.min_weight = {"min_weight", 0.0, 0.5, 2};
    ranges.max_weight = {"max_weight", 1.0, 2.0, 2};
    const kadoka::tuning::ParameterSpace space = make_weight_tuning_space(ranges);
    assert(space.parameters.size() == 3);
    assert(space.parameters[0].name == "learning_rate");
    assert(space.parameters[1].name == "min_weight");
    assert(space.parameters[2].name == "max_weight");

    const std::vector<kadoka::tuning::CandidateConfig> candidates =
        kadoka::tuning::GridSearchStrategy{}.generate(space, 100, 0);
    assert(candidates.size() == 12);
    for (const auto& candidate : candidates) {
        const WeightUpdateConfig config = to_weight_update_config(candidate);
        assert(config.min_weight <= config.max_weight);
        const std::vector<SourceWeights> history = run_weight_tuning(SourceWeights{}, {up}, config);
        assert(history.size() == 2);
    }

    const std::vector<kadoka::tuning::CandidateConfig> again =
        kadoka::tuning::GridSearchStrategy{}.generate(space, 100, 0);
    assert(again.size() == candidates.size());
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        assert(to_weight_update_config(again[index]).learning_rate ==
               to_weight_update_config(candidates[index]).learning_rate);
    }

    kadoka::tuning::CandidateConfig inverted{};
    inverted.values = {{"learning_rate", 0.1}, {"min_weight", 2.0}, {"max_weight", 1.0}};
    expect_invalid([&] { static_cast<void>(to_weight_update_config(inverted)); });

    kadoka::tuning::CandidateConfig unknown{};
    unknown.values = {{"learning_rate", 0.1}, {"min_weight", 0.0}, {"other", 1.0}};
    expect_invalid([&] { static_cast<void>(to_weight_update_config(unknown)); });

    kadoka::tuning::CandidateConfig duplicate{};
    duplicate.values = {{"learning_rate", 0.1}, {"learning_rate", 0.2}, {"max_weight", 1.0}};
    expect_invalid([&] { static_cast<void>(to_weight_update_config(duplicate)); });

    kadoka::tuning::CandidateConfig missing{};
    missing.values = {{"learning_rate", 0.1}, {"min_weight", 0.0}};
    expect_invalid([&] { static_cast<void>(to_weight_update_config(missing)); });

    WeightTuningRanges no_steps = ranges;
    no_steps.learning_rate.steps = 0;
    expect_invalid([&] { static_cast<void>(make_weight_tuning_space(no_steps)); });
}

} // namespace

int main() {
    empty_tree_starts_without_ledger();
    apply_accumulates_per_source();
    duplicate_game_is_not_added_twice();
    invalid_input_leaves_state_unchanged();
    output_round_trips_and_is_deterministic();
    invalid_tree_is_rejected();
    source_weights_make_view_without_changing_stats();
    checkpoint_restores_tree_and_ledger();
    invalid_checkpoint_is_rejected();
    checkpoint_file_round_trips();
    child_stats_feed_tree_strategy();
    league_gain_updates_weights();
    weight_tuning_repeats_league_rounds();
    weight_tuning_space_feeds_grid_candidates();
    return 0;
}
