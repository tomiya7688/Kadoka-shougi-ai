// {
//   責務: [negai_learning_cycles: 空の木から始めて、願いの大樹の学習サイクルを指定回数だけ順に回し、各サイクルの記録を JSON で出す],
//   依存: [kadoka_shogi_tree_training の学習サイクル・配布パッケージ・Recipe 接続、kadoka_shogi_tree_strategy の PUCT]
// }

#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tree_training/learning_cycle.hpp"
#include "kadoka/tree_training/negai_package.hpp"
#include "kadoka/tree_training/recipe_link.hpp"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_training::CompareSide;
using kadoka::tree_training::LearningCyclePlan;
using kadoka::tree_training::LearningTrigger;
using kadoka::tree_training::TreeTrainingBaseModel;

// {
//   責務: [CliOptions: 実行条件（サイクル数・局数・契機・比較・時間上限・出力先）を保持する],
//   フィールド: [cycles: サイクル数] [games: 1サイクルの自己対局数] [trigger_every_n: 0 なら終局ごと、正なら N 局ごと] [pairs: 比較の組数] [simulations: 1手あたりの再探索回数] [opening_plies: 比較の開始局面を作る無作為手数] [seed: 基準の乱数の種] [min_score_rate: 採用の下限] [time_ms: 1サイクルの時間上限（ミリ秒）] [max_plies: 手数上限] [out_dir: 配布パッケージの出力先（空なら出さない）]
// }
struct CliOptions {
    std::uint32_t cycles{3};
    std::uint32_t games{8};
    std::uint32_t trigger_every_n{0};
    std::uint32_t pairs{4};
    std::uint32_t simulations{16};
    std::uint32_t opening_plies{4};
    std::uint64_t seed{1};
    double min_score_rate{0.5};
    std::uint64_t time_ms{600000};
    std::uint32_t max_plies{256};
    std::string out_dir{};
};

// {
//   責務: [parse_options: コマンドライン引数を CliOptions にする],
//   処理: [1: 引数を順に読む] [2: 値の無いものと未知の引数を拒否する] [3: 数値を変換する],
//   引数: [argc: 引数の数] [argv: 引数の列],
//   戻り値: [options: 解析結果],
//   副作用: [なし],
//   エラー: [不正な引数は std::invalid_argument]
// }
CliOptions parse_options(int argc, char** argv) {
    CliOptions options{};
    for (int index = 1; index < argc; index += 2) {
        const std::string_view key = argv[index];
        if (index + 1 >= argc)
            throw std::invalid_argument("missing value for " + std::string(key));
        const std::string value = argv[index + 1];
        if (key == "--cycles")
            options.cycles = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--games")
            options.games = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--every")
            options.trigger_every_n = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--pairs")
            options.pairs = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--simulations")
            options.simulations = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--opening-plies")
            options.opening_plies = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--seed")
            options.seed = std::stoull(value);
        else if (key == "--min-rate")
            options.min_score_rate = std::stod(value);
        else if (key == "--time-ms")
            options.time_ms = std::stoull(value);
        else if (key == "--max-plies")
            options.max_plies = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--out-dir")
            options.out_dir = value;
        else
            throw std::invalid_argument("unknown option: " + std::string(key));
    }
    return options;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const CliOptions options = parse_options(argc, argv);
        PuctStrategy strategy(1.0); // 探索係数 1.0 は仮の値（Issue #197）

        TreeTrainingBaseModel champion;
        std::vector<std::string> dataset_ids;
        for (std::uint32_t cycle = 0; cycle < options.cycles; ++cycle) {
            LearningCyclePlan plan{};
            plan.seed = options.seed + cycle;
            plan.games = options.games;
            plan.max_plies = options.max_plies;
            plan.dataset_id = "negai_selfplay_c" + std::to_string(cycle);
            plan.game_id_prefix = "c" + std::to_string(cycle);
            plan.trigger = options.trigger_every_n == 0 ? LearningTrigger::PerGame : LearningTrigger::EveryNGames;
            plan.every_n_games = options.trigger_every_n;
            plan.compare.seed = options.seed + 1000 + cycle;
            plan.compare.pairs = options.pairs;
            plan.compare.max_plies = options.max_plies;
            plan.compare.simulations = options.simulations;
            plan.compare.opening_plies = options.opening_plies;
            plan.side = CompareSide{"tuned", &strategy, kadoka::tree_training::all_sources_weight()};
            plan.min_score_rate = options.min_score_rate;
            plan.max_wall_clock_ms = options.time_ms;
            dataset_ids.push_back(plan.dataset_id);

            kadoka::tree_training::LearningCycleOutcome outcome =
                kadoka::tree_training::run_learning_cycle(champion, plan);
            std::cout << kadoka::tree_training::learning_cycle_to_json(outcome.report) << std::flush;
            champion = std::move(outcome.champion);
        }

        if (!options.out_dir.empty()) {
            // 配布パッケージに Recipe 全体を入れる。使用 dataset は全サイクル分を列挙する。
            std::vector<kadoka::shogi::training::DatasetRecipeWeight> datasets;
            for (const std::string& id : dataset_ids) {
                kadoka::shogi::training::DatasetRecipeWeight weight{};
                weight.dataset_id = id;
                weight.dataset_revision = "sha256:" + kadoka::dataset::sha256_hex(id);
                weight.weight = 1.0;
                datasets.push_back(weight);
            }
            kadoka::shogi::training::TrainingSourceWeights sources{};
            sources.self = 1.0;
            const std::string recipe_json = kadoka::tree_training::make_negai_recipe_json(
                datasets, sources, "{\"self_play_policy\":\"uniform_legal_v1\"}", options.cycles);

            kadoka::tree_training::NegaiPackageSpec spec{};
            spec.recipe_id = "negai_no_taiju_recipe_v1";
            spec.recipe_json = recipe_json;
            spec.puct_exploration = 1.0;
            spec.uct_exploration = 1.0;
            kadoka::tree_training::write_negai_package(std::filesystem::path(options.out_dir), champion, spec);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "negai_learning_cycles: " << error.what() << "\n";
        return 2;
    }
}
