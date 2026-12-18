#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/position.hpp"
#include "kadoka/training/training_recipe.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tree_training/tree_search_compare.hpp"
#include "kadoka/tree_training/tree_search_log.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_strategy::UctStrategy;
using kadoka::tree_training::all_sources_weight;
using kadoka::tree_training::collect_search_logs;
using kadoka::tree_training::compare_tree_sides;
using kadoka::tree_training::ComparePlan;
using kadoka::tree_training::CompareSide;
using kadoka::tree_training::ComparisonResult;
using kadoka::tree_training::GameRecord;
using kadoka::tree_training::SearchLogDatasetSpec;
using kadoka::tree_training::SearchLogEntry;
using kadoka::tree_training::SelfPlayConfig;
using kadoka::tree_training::SourceWeights;
using kadoka::tree_training::TreeTrainingBaseModel;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_learned_model: 固定の seed の自己対局を取り込んだ木を作る],
//   処理: [1: 自己対局を生成する] [2: 木へ取り込む],
//   引数: [なし],
//   戻り値: [model: 学習済みの木],
//   副作用: [なし],
//   エラー: [取り込みに失敗したら例外]
// }
TreeTrainingBaseModel make_learned_model() {
    SelfPlayConfig config;
    config.seed = 7;
    config.games = 12;
    config.max_plies = 40;
    config.dataset_id = "self_compare_v1";
    config.game_id_prefix = "g";
    TreeTrainingBaseModel model;
    model.learn_games(kadoka::tree_training::generate_self_play_games(config));
    return model;
}

// {
//   責務: [test_compare_is_reproducible: 同じ条件の同条件比較は同じ勝敗になり、局数と勝敗の合計が一致する],
//   処理: [1: UCT と PUCT を2回比べる] [2: 結果の一致と局数を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が破れたら例外]
// }
void test_compare_is_reproducible() {
    const TreeTrainingBaseModel model = make_learned_model();
    const UctStrategy uct(1.0);
    const PuctStrategy puct(1.0);
    const CompareSide first{"tuned", &puct, all_sources_weight()};
    const CompareSide second{"reference", &uct, all_sources_weight()};
    ComparePlan plan;
    plan.seed = 11;
    plan.pairs = 4;
    plan.max_plies = 40;

    const ComparisonResult a = compare_tree_sides(model, first, second, plan);
    const ComparisonResult b = compare_tree_sides(model, first, second, plan);
    require(a.games == 8, "pairs of two games should give eight games");
    require(a.first_wins + a.second_wins + a.draws == a.games, "outcome counts must add up");
    require(a.first_wins == b.first_wins && a.second_wins == b.second_wins && a.draws == b.draws,
            "same-condition comparison must be reproducible");
    require(a.first_score_rate() >= 0.0 && a.first_score_rate() <= 1.0, "score rate must be in [0, 1]");
    require(a.records.size() == a.games, "every game must have an end-reason record");
    std::uint64_t record_draws = 0;
    for (const auto& record : a.records) {
        if (record.outcome == 2)
            ++record_draws;
        require(record.reason != kadoka::tree_training::GameEndReason::PlyLimit || record.plies == plan.max_plies,
                "ply-limit games must have played exactly max_plies");
    }
    require(record_draws == a.draws, "record draws must match the draw count");
    for (const auto& record : a.records) {
        require(record.max_position_count >= 1 && record.distinct_positions >= 1,
                "every game must record position counts");
        require(!record.start_sfen.empty(), "every game must record its start position");
        if (record.reason == kadoka::tree_training::GameEndReason::Repetition)
            require(record.max_position_count >= 4, "a repetition draw needs four occurrences");
    }
    // 千日手の裁定を切ると、同じ条件で旧挙動（手数上限まで）になり、再現できる。
    ComparePlan no_repetition = plan;
    no_repetition.adjudicate_repetition = false;
    const ComparisonResult c = compare_tree_sides(model, first, second, no_repetition);
    for (const auto& record : c.records)
        require(record.reason != kadoka::tree_training::GameEndReason::Repetition &&
                    record.reason != kadoka::tree_training::GameEndReason::PerpetualCheckLoss,
                "repetition must not be adjudicated when disabled");
    const double mirror =
        (static_cast<double>(a.second_wins) + 0.5 * static_cast<double>(a.draws)) / static_cast<double>(a.games);
    require(std::abs(a.first_score_rate() + mirror - 1.0) < 1e-9, "swapping sides must mirror the score rate");
}

// {
//   責務: [test_compare_on_empty_tree: 空の木でも比較が完了し、不正な計画は拒否される],
//   処理: [1: 空の木で比較する] [2: 手数上限0を拒否する] [3: 方式が null を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が破れたら例外]
// }
void test_compare_on_empty_tree() {
    const TreeTrainingBaseModel empty;
    const UctStrategy uct(1.0);
    const PuctStrategy puct(1.0);
    const CompareSide first{"tuned", &puct, all_sources_weight()};
    const CompareSide second{"reference", &uct, all_sources_weight()};
    ComparePlan plan;
    plan.pairs = 1;
    const ComparisonResult result = compare_tree_sides(empty, first, second, plan);
    require(result.games == 2, "empty tree should still play two games");

    ComparePlan zero = plan;
    zero.max_plies = 0;
    bool rejected = false;
    try {
        compare_tree_sides(empty, first, second, zero);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero max_plies must be rejected");

    const CompareSide broken{"broken", nullptr, all_sources_weight()};
    rejected = false;
    try {
        compare_tree_sides(empty, broken, second, plan);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "null strategy must be rejected");
}

// {
//   責務: [test_child_views_and_log: 子辺の重みつき統計から探索ログを作り、停止理由と根の値を確かめる],
//   処理: [1: 開始局面の子辺を読む] [2: 訪問合計と確信度を確かめる] [3: 予算と未知局面の停止理由を確かめる] [4: 不正な重みを拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が破れたら例外]
// }
void test_child_views_and_log() {
    const TreeTrainingBaseModel model = make_learned_model();
    const std::string start = kadoka::shogi::Position::startpos().to_sfen();
    const auto views = model.child_views(start, all_sources_weight());
    require(!views.empty(), "start position must have children after learning");

    std::uint64_t total = 0;
    for (const auto& view : views)
        total += view.visits;
    require(total > 0, "start children must have visits");

    const SearchLogEntry entry = kadoka::tree_training::build_search_log_entry(model, start, all_sources_weight(), 1);
    require(entry.root_visits == total, "root visits must equal the sum of child visits");
    require(entry.confidence > 0.0 && entry.confidence <= 1.0, "confidence must be in (0, 1]");
    require(entry.stop_reason == "budget_exhausted", "budget 1 must stop as budget_exhausted");

    const SearchLogEntry unknown =
        kadoka::tree_training::build_search_log_entry(model, "9/9/9/9/9/9/9/9/9 b - 1", all_sources_weight(), 10);
    require(unknown.stop_reason == "no_children", "unknown position must report no_children");

    bool rejected = false;
    SourceWeights negative = all_sources_weight();
    negative[0] = -1.0;
    try {
        model.child_views(start, negative);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative source weight must be rejected");
}

// {
//   責務: [test_search_log_files_and_registry: 探索ログを JSON Lines で書き、Dataset Registry と Recipe の参照を接続する],
//   処理: [1: 対局から探索ログを作る] [2: ファイルへ書いて行数を確かめる] [3: Registry へ登録する] [4: 未登録の Recipe 参照を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [一時ディレクトリを作って消す],
//   エラー: [条件が破れたら例外]
// }
void test_search_log_files_and_registry() {
    const TreeTrainingBaseModel model = make_learned_model();
    SelfPlayConfig config;
    config.seed = 7;
    config.games = 3;
    config.max_plies = 40;
    config.dataset_id = "self_compare_v1";
    config.game_id_prefix = "g";
    const std::vector<GameRecord> games = kadoka::tree_training::generate_self_play_games(config);

    const auto entries = collect_search_logs(model, games, all_sources_weight(), 4, 5);
    require(entries.size() == 5, "search log entries must stop at the limit");

    const auto directory =
        std::filesystem::temp_directory_path() / ("kadoka_tree_compare_test_" + std::to_string(entries.size()));
    std::filesystem::remove_all(directory);
    kadoka::tree_training::write_search_logs(directory / "search_log.jsonl", entries);
    std::ifstream input(directory / "search_log.jsonl");
    std::string line;
    std::size_t lines = 0;
    while (std::getline(input, line)) {
        require(line.rfind("{\"format\":\"kadoka.search_log\"", 0) == 0, "each line must start with the format name");
        ++lines;
    }
    require(lines == 5, "one line per search log entry");

    kadoka::dataset::DatasetRegistry registry(directory / "registry");
    SearchLogDatasetSpec spec;
    spec.dataset_id = "negai_search_log_v1";
    spec.generator_model_version = "v1";
    spec.search_config_hash = kadoka::dataset::sha256_hex("search");
    spec.training_config_hash = kadoka::dataset::sha256_hex("training");
    spec.created_at = "2026-12-18T00:00:00Z";
    spec.license = "MIT";
    kadoka::tree_training::register_search_log_dataset(registry, spec);
    require(registry.get("negai_search_log_v1").has_value(), "search log dataset must be registered");

    kadoka::shogi::training::OfficialTrainingRecipe recipe;
    recipe.datasets.push_back(kadoka::shogi::training::DatasetRecipeWeight{"negai_search_log_v1", "r1", 1.0});
    kadoka::tree_training::check_recipe_dataset_references(recipe, registry);

    recipe.datasets.push_back(kadoka::shogi::training::DatasetRecipeWeight{"unknown_dataset", "r1", 0.0});
    bool rejected = false;
    try {
        kadoka::tree_training::check_recipe_dataset_references(recipe, registry);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "unknown recipe dataset reference must be rejected");

    std::filesystem::remove_all(directory);
}

} // namespace

int main() {
    try {
        test_compare_is_reproducible();
        test_compare_on_empty_tree();
        test_child_views_and_log();
        test_search_log_files_and_registry();
    } catch (const std::exception& error) {
        std::cerr << "tree_search_compare_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "tree_search_compare_test passed\n";
    return 0;
}
