#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree_training/negai_package.hpp"
#include "kadoka/tree_training/recipe_link.hpp"
#include "kadoka/tree_training/source_stats.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::tree::deserialize_pure_tree;
using kadoka::shogi::tree::serialize_pure_tree;
using kadoka::tree_training::all_sources_weight;
using kadoka::tree_training::DataSource;
using kadoka::tree_training::GameRecord;
using kadoka::tree_training::GameResult;
using kadoka::tree_training::generate_self_play_games;
using kadoka::tree_training::load_negai_model;
using kadoka::tree_training::NegaiPackageSpec;
using kadoka::tree_training::SelfPlayConfig;
using kadoka::tree_training::SourceStatsTable;
using kadoka::tree_training::SourceWeights;
using kadoka::tree_training::training_config_hash;
using kadoka::tree_training::TreeTrainingBaseModel;
using kadoka::tree_training::write_negai_package;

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
//   責務: [expect_throws: 処理が invalid_argument を送出することを確かめる],
//   処理: [1: 処理を実行する] [2: invalid_argument なら成功とする] [3: 送出されなければ失敗とする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   エラー: [送出されない、または別の例外なら runtime_error]
// }
template <typename Action> void expect_invalid_argument(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [sample_game: 手で決めた短い対局を作る（先手勝ち）],
//   処理: [1: 3手の指し手列と結果を入れる],
//   引数: [dataset_id: データセット識別子] [game_id: 対局識別子] [source: データ源] [result: 結果],
//   戻り値: [game: 対局],
//   副作用: [なし],
//   エラー: [なし]
// }
GameRecord sample_game(const std::string& dataset_id, const std::string& game_id, DataSource source,
                       GameResult result = GameResult::BlackWin) {
    GameRecord game;
    game.dataset_id = dataset_id;
    game.game_id = game_id;
    game.source = source;
    game.moves_usi = {"7g7f", "3c3d", "2g2f"};
    game.result = result;
    return game;
}

// {
//   責務: [test_source_stats_keeps_raw_and_views_differ: 生統計を変えずに、Recipe の重みごとに違う見え方を作れることを確かめる],
//   処理: [1: 自分と相手のデータ源へ勝敗を入れる] [2: 重みを変えて見え方を作る] [3: 生統計が変わらないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_source_stats_keeps_raw_and_views_differ() {
    SourceStatsTable table;
    table.add_outcome("n1", DataSource::Self, 1);
    table.add_outcome("n1", DataSource::Self, 1);
    table.add_outcome("n1", DataSource::League, -1);
    table.add_outcome("n1", DataSource::League, 0);

    const auto raw_before = table.raw("n1");
    require(raw_before[0].visits == 2 && raw_before[0].wins == 2, "self raw counts");
    require(raw_before[1].visits == 2 && raw_before[1].losses == 1 && raw_before[1].draws == 1, "league raw counts");

    SourceWeights self_only{1.0, 0.0, 0.0, 0.0, 0.0};
    SourceWeights league_only{0.0, 1.0, 0.0, 0.0, 0.0};
    const auto self_view = table.weighted_view("n1", self_only);
    const auto league_view = table.weighted_view("n1", league_only);
    require(std::abs(self_view.mean_value - 1.0) < 1e-12, "self-only mean must be +1");
    require(std::abs(league_view.mean_value + 0.5) < 1e-12, "league-only mean must be -0.5");
    require(self_view.visits == 4 && league_view.visits == 4, "raw visits are not weighted");
    require(std::abs(self_view.weight_total - 2.0) < 1e-12 && std::abs(league_view.weight_total - 2.0) < 1e-12,
            "weighted visits must count only the weighted sources");

    const auto all_view = table.weighted_view("n1", all_sources_weight());
    require(all_view.visits == 4, "all-sources visits");
    require(std::abs(all_view.mean_value - 0.25) < 1e-12, "all-sources mean must be (2-1)/4");

    const auto raw_after = table.raw("n1");
    require(raw_after[0].visits == raw_before[0].visits && raw_after[1].losses == raw_before[1].losses,
            "raw statistics must not change after building views");
}

// {
//   責務: [test_source_stats_variance: 勝敗から分散を正しく求めることを確かめる],
//   処理: [1: 勝ち2・負け2の統計を作る] [2: 平均0・分散1になることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_source_stats_variance() {
    SourceStatsTable table;
    table.add_outcome("e1", DataSource::External, 1);
    table.add_outcome("e1", DataSource::External, -1);
    const auto stats = table.raw("e1")[static_cast<std::size_t>(DataSource::External)];
    require(std::abs(stats.mean_value()) < 1e-12, "mean of +1/-1 must be 0");
    require(std::abs(stats.value_variance() - 1.0) < 1e-12, "variance of +1/-1 must be 1");
}

// {
//   責務: [test_source_stats_dedup_and_text_roundtrip: 同じ game_id と dataset_id の二重加算を防ぎ、保存形式を往復できることを確かめる],
//   処理: [1: 同じ組は二回目を拒否する] [2: 別の dataset_id は許す] [3: 保存して復元すると同じ文字列になる] [4: 不正な識別子は拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_source_stats_dedup_and_text_roundtrip() {
    SourceStatsTable table;
    require(table.mark_game_applied("ds1", "g1"), "first application must be accepted");
    require(!table.mark_game_applied("ds1", "g1"), "second application must be rejected");
    require(table.mark_game_applied("ds2", "g1"), "same game id in another dataset is a different game");
    table.add_outcome("n0", DataSource::HumanKifu, 0);

    const std::string text = table.to_text();
    const SourceStatsTable restored = SourceStatsTable::from_text(text);
    require(restored.to_text() == text, "source stats text must round-trip");
    require(restored.applied_games().size() == 2, "applied games must be restored");

    expect_invalid_argument(
        [] {
            SourceStatsTable bad;
            bad.add_outcome("bad key", DataSource::Self, 1);
        },
        "identifier with a space must be rejected");
    expect_invalid_argument(
        [] {
            SourceStatsTable bad;
            bad.add_outcome("n0", DataSource::Self, 2);
        },
        "outcome value 2 must be rejected");
    expect_invalid_argument(
        [] {
            SourceStatsTable bad;
            (void)bad.weighted_view("n0", {-1.0, 0.0, 0.0, 0.0, 0.0});
        },
        "negative weight must be rejected");
}

// {
//   責務: [test_self_play_is_reproducible: 同じ seed の自己対局が同じ列になり、設定ハッシュも安定することを確かめる],
//   処理: [1: 同じ設定で二回生成して比べる] [2: seed を変えると違う列になることを確かめる] [3: 設定ハッシュの一致と差を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_self_play_is_reproducible() {
    SelfPlayConfig config{};
    config.seed = 20261218;
    config.games = 3;
    config.max_plies = 40;
    config.dataset_id = "selfplay";
    config.game_id_prefix = "sp";

    const auto first = generate_self_play_games(config);
    const auto second = generate_self_play_games(config);
    require(first.size() == 3, "three games must be generated");
    require(first.size() == second.size(), "same config must give the same number of games");
    for (std::size_t index = 0; index < first.size(); ++index) {
        require(first[index].moves_usi == second[index].moves_usi, "same seed must give the same moves");
        require(first[index].result == second[index].result, "same seed must give the same result");
        require(first[index].source == DataSource::Self, "self-play games must have the self source");
        require(first[index].moves_usi.size() <= config.max_plies, "games must respect the ply limit");
    }

    SelfPlayConfig other = config;
    other.seed = 7;
    const auto different = generate_self_play_games(other);
    bool any_difference = false;
    for (std::size_t index = 0; index < first.size(); ++index)
        any_difference = any_difference || first[index].moves_usi != different[index].moves_usi;
    require(any_difference, "a different seed must change at least one game");

    require(training_config_hash(config) == training_config_hash(config), "config hash must be stable");
    require(training_config_hash(config) != training_config_hash(other), "config hash must depend on the seed");
    require(training_config_hash(config).size() == 16, "config hash must be 16 hex digits");

    SelfPlayConfig zero_plies = config;
    zero_plies.max_plies = 0;
    expect_invalid_argument([&] { (void)generate_self_play_games(zero_plies); }, "zero ply limit must be rejected");
}

// {
//   責務: [test_learning_from_empty_tree: 空の木から1局を取り込み、再取り込みを拒否し、不正な局は何も変えないことを確かめる],
//   処理: [1: 空の木の状態を確かめる] [2: 1局を取り込み、ノードと辺の数を確かめる] [3: 同じ局の再取り込みは変えない] [4: 非合法手の局は拒否して変えない],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_learning_from_empty_tree() {
    TreeTrainingBaseModel model;
    require(model.node_count() == 0 && model.edge_count() == 0, "a new model must be empty");
    require(model.export_pure_tree().nodes().empty(), "an empty model must export an empty tree");

    require(model.learn_game(sample_game("ds1", "g1", DataSource::Self)), "first game must be applied");
    require(model.node_count() == 4, "three moves make four nodes");
    require(model.edge_count() == 3, "three moves make three edges");
    const std::string after_first = model.stats().to_text();

    require(!model.learn_game(sample_game("ds1", "g1", DataSource::Self)),
            "same dataset and game must not be applied twice");
    require(model.stats().to_text() == after_first, "duplicate game must not change statistics");

    GameRecord illegal = sample_game("ds1", "g2", DataSource::Self);
    illegal.moves_usi = {"7g7f", "7g7f"};
    expect_invalid_argument([&] { (void)model.learn_game(illegal); }, "illegal move must be rejected");
    require(model.stats().to_text() == after_first, "rejected game must not change statistics");
    require(model.node_count() == 4, "rejected game must not add nodes");

    const auto pure = model.export_pure_tree();
    require(pure.nodes().size() == 4 && pure.edges().size() == 3, "exported tree must mirror the model");
    require(pure.root_node_id().has_value(), "exported tree must have a root");
    const auto& root = pure.nodes().front();
    require(root.visits == 1 && root.wins + root.losses + root.draws == root.visits, "root visit must be counted once");
}

// {
//   責務: [test_outcome_is_from_mover_perspective: 勝敗が手番側の視点で数えられることを確かめる],
//   処理: [1: 先手勝ちの局を取り込む] [2: 根（先手番）は勝ち、後手番のノードは負けになることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_outcome_is_from_mover_perspective() {
    TreeTrainingBaseModel model;
    require(model.learn_game(sample_game("ds1", "g1", DataSource::Self, GameResult::BlackWin)), "game must be applied");
    const auto pure = model.export_pure_tree();
    require(pure.nodes()[0].wins == 1 && pure.nodes()[0].losses == 0, "root (black to move) wins");
    require(pure.nodes()[1].wins == 0 && pure.nodes()[1].losses == 1, "white to move at node 1 loses");
    require(pure.nodes()[2].wins == 1, "black to move at node 2 wins");
    require(pure.edges()[0].wins == 1, "black's first move is a win for black");
    require(pure.edges()[1].losses == 1, "white's move is a loss for white");
}

// {
//   責務: [test_same_self_play_gives_same_tree: 同じ seed の自己対局から作った木と統計が、保存形式で同じになることを確かめる],
//   処理: [1: 同じ設定の対局を二つの空木へ取り込む] [2: 保存形式の文字列を比べる] [3: Pure Tree 形式と復元の往復を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_same_self_play_gives_same_tree() {
    SelfPlayConfig config{};
    config.seed = 42;
    config.games = 4;
    config.max_plies = 30;
    config.dataset_id = "selfplay";
    config.game_id_prefix = "sp";

    TreeTrainingBaseModel first;
    TreeTrainingBaseModel second;
    require(first.learn_games(generate_self_play_games(config)) == 4, "all four self-play games must be applied");
    require(second.learn_games(generate_self_play_games(config)) == 4,
            "all four self-play games must be applied again");
    require(first.stats().to_text() == second.stats().to_text(), "same self-play must give the same statistics");
    require(serialize_pure_tree(first.export_pure_tree()) == serialize_pure_tree(second.export_pure_tree()),
            "same self-play must give the same Pure Tree");
    require(first.dataset_ids() == std::vector<std::string>{"selfplay"}, "dataset ids must list the used dataset");

    const auto restored = TreeTrainingBaseModel::restore(first.export_pure_tree(), first.stats());
    require(restored.stats().to_text() == first.stats().to_text(), "restore must keep statistics");
    require(restored.node_count() == first.node_count() && restored.edge_count() == first.edge_count(),
            "restore must keep structure");
    require(serialize_pure_tree(restored.export_pure_tree()) == serialize_pure_tree(first.export_pure_tree()),
            "restored tree must export the same Pure Tree");

    // 復元後も続きを取り込めて、追加分だけ増える。
    TreeTrainingBaseModel resumed = restored;
    require(resumed.learn_game(sample_game("ds2", "g9", DataSource::League)), "resumed model must accept new games");
}

// {
//   責務: [test_mixed_sources_are_kept_separately: 異なるデータ源の対局が別々に残り、同じ木を別の重みで評価できることを確かめる],
//   処理: [1: 自己対局と相手対局を同じ木へ入れる] [2: 根の統計がデータ源ごとに残ることを確かめる] [3: 重みの違う二つの見え方が違うことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_mixed_sources_are_kept_separately() {
    TreeTrainingBaseModel model;
    require(model.learn_game(sample_game("ds_self", "s1", DataSource::Self, GameResult::BlackWin)), "self game");
    require(model.learn_game(sample_game("ds_league", "l1", DataSource::League, GameResult::WhiteWin)), "league game");

    const auto root = model.stats().raw("n0");
    require(root[static_cast<std::size_t>(DataSource::Self)].wins == 1, "self source keeps its own root win");
    require(root[static_cast<std::size_t>(DataSource::League)].losses == 1, "league source keeps its own root loss");

    SourceWeights recipe_a{1.0, 0.0, 0.0, 0.0, 0.0};
    SourceWeights recipe_b{0.0, 1.0, 0.0, 0.0, 0.0};
    const auto view_a = model.stats().weighted_view("n0", recipe_a);
    const auto view_b = model.stats().weighted_view("n0", recipe_b);
    require(view_a.mean_value > 0.0 && view_b.mean_value < 0.0, "different recipes must see different values");
    require(model.stats().raw("n0")[0].visits == 1, "building views must not change raw statistics");
    require(model.dataset_ids() == std::vector<std::string>({"ds_league", "ds_self"}), "dataset ids must be sorted");
}

// {
//   責務: [test_package_roundtrip: 配布パッケージを書き出し、読み戻すと同じモデルになり、必要なファイルが揃うことを確かめる],
//   処理: [1: 一時ディレクトリへ書く] [2: 読み戻して統計と木が同じか確かめる] [3: metadata と評価結果の欄を確かめる] [4: 負の探索係数を拒否する] [5: 一時ディレクトリを消す],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [一時ディレクトリを作って消す],
//   エラー: [期待と違えば runtime_error]
// }
void test_package_roundtrip() {
    SelfPlayConfig config{};
    config.seed = 99;
    config.games = 2;
    config.max_plies = 24;
    config.dataset_id = "selfplay";
    config.game_id_prefix = "pk";

    TreeTrainingBaseModel model;
    require(model.learn_games(generate_self_play_games(config)) == 2, "both self-play games must be applied");

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("kadoka_negai_package_test_" + std::to_string(stamp));
    NegaiPackageSpec spec{};
    spec.recipe_id = "recipe_v1";
    kadoka::shogi::training::TrainingSourceWeights sources{};
    sources.self = 1.0;
    spec.recipe_json = kadoka::tree_training::make_negai_recipe_json({{"selfplay", "rev_selfplay_v1", 1.0}}, sources,
                                                                     "{\"policy\":\"uniform_legal_v1\"}", 1);
    spec.uct_exploration = 1.4;
    spec.puct_exploration = 1.0;
    spec.self_play_config_hash = training_config_hash(config);
    write_negai_package(directory, model, spec);

    for (const char* name : {"metadata.json", "tree.dat", "source_stats.dat", "search_config.json", "tuning_state.json",
                             "training_recipe.json", "evaluation.json"}) {
        require(std::filesystem::exists(directory / name), std::string("package must contain ") + name);
    }

    const TreeTrainingBaseModel loaded = load_negai_model(directory);
    require(loaded.stats().to_text() == model.stats().to_text(), "loaded statistics must match");
    require(serialize_pure_tree(loaded.export_pure_tree()) == serialize_pure_tree(model.export_pure_tree()),
            "loaded tree must match");

    std::ifstream metadata_file(directory / "metadata.json");
    const std::string metadata((std::istreambuf_iterator<char>(metadata_file)), std::istreambuf_iterator<char>());
    require(metadata.find("\"model_id\": \"kadoka.shogi.negai_no_taiju\"") != std::string::npos,
            "model_id must be written");
    require(metadata.find("\"recipe_id\": \"recipe_v1\"") != std::string::npos, "recipe id must be tracked");
    require(metadata.find("\"self_play_config_hash\": \"" + spec.self_play_config_hash + "\"") != std::string::npos,
            "self-play config hash must be tracked");
    require(metadata.find("\"learned_games\": 2") != std::string::npos, "learned game count must be tracked");

    std::ifstream evaluation_file(directory / "evaluation.json");
    const std::string evaluation((std::istreambuf_iterator<char>(evaluation_file)), std::istreambuf_iterator<char>());
    require(evaluation.find("\"status\": \"not_evaluated\"") != std::string::npos, "evaluation must say not evaluated");

    // training_recipe.json は Recipe 全体（使用 dataset・重み・設定）を持つ。
    std::ifstream recipe_file(directory / "training_recipe.json");
    const std::string recipe_text((std::istreambuf_iterator<char>(recipe_file)), std::istreambuf_iterator<char>());
    require(recipe_text == spec.recipe_json, "training_recipe.json must hold the whole recipe");
    const auto recipe = kadoka::shogi::training::deserialize_training_recipe(recipe_text);
    require(recipe.datasets.size() == 1 && recipe.datasets[0].dataset_id == "selfplay",
            "recipe must track the dataset used");

    NegaiPackageSpec bad = spec;
    bad.uct_exploration = -1.0;
    expect_invalid_argument([&] { write_negai_package(directory, model, bad); },
                            "negative exploration must be rejected");

    NegaiPackageSpec no_recipe = spec;
    no_recipe.recipe_json.clear();
    expect_invalid_argument([&] { write_negai_package(directory, model, no_recipe); },
                            "a package without the whole recipe must be rejected");

    std::filesystem::remove_all(directory);
}

} // namespace

int main() {
    try {
        test_source_stats_keeps_raw_and_views_differ();
        test_source_stats_variance();
        test_source_stats_dedup_and_text_roundtrip();
        test_self_play_is_reproducible();
        test_learning_from_empty_tree();
        test_outcome_is_from_mover_perspective();
        test_same_self_play_gives_same_tree();
        test_mixed_sources_are_kept_separately();
        test_package_roundtrip();
    } catch (const std::exception& error) {
        std::cerr << "tree_training_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "tree_training_test passed\n";
    return 0;
}
