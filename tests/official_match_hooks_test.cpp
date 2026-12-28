#include "kadoka/official/generation_runner.hpp"
#include "kadoka/official/hooks.hpp"
#include "kadoka/official/match_hooks.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training/checkpoint_manager.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::best::ArtifactReference;
using namespace kadoka::official;

// 失敗した検査の件数です。
int g_failures = 0;

// 検査を短時間で終える対局条件です（2局・12手）。
constexpr std::uint64_t kGames = 2;
constexpr std::uint32_t kPlies = 12;

/*
{
  "責務": {
    "check": "条件を1件検査し、失敗を数える"
  },
  "引数": {
    "ok": "条件の結果", "what": "検査内容"
  }
}
*/
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

/*
{
  "責務": {
    "make_config": "作業directory以下に保存する世代の設定を作る"
  },
  "引数": {
    "root": "作業directory", "generation": "世代番号", "champion": "公式モデル"
  },
  "戻り値": {
    "config": "実行設定"
  }
}
*/
RunnerConfig make_config(const std::filesystem::path& root, std::uint64_t generation,
                         const ArtifactReference& champion) {
    RunnerConfig config;
    config.state_path = root / ("state" + std::to_string(generation) + ".json");
    config.decision_path = root / ("decision" + std::to_string(generation) + ".json");
    config.generation = generation;
    config.initial_champion = champion;
    config.thresholds.min_games_champion = kGames;
    config.thresholds.min_games_candidate = kGames;
    return config;
}

/*
{
  "責務": {
    "make_hooks": "実対局と trainer_v1 を接続したフックを作る"
  },
  "引数": {
    "root": "作業directory"
  },
  "戻り値": {
    "hooks": "フック一式"
  }
}
*/
RunnerHooks make_hooks(const std::filesystem::path& root) {
    MatchSettings settings;
    settings.games = kGames;
    settings.max_plies = kPlies;
    const EngineFactory factory = make_trainer_v1_engine_factory();
    RunnerHooks hooks;
    hooks.selfplay = make_match_selfplay_hook(factory, root / "selfplay", settings);
    hooks.train = make_trainer_v1_train_hook(root / "checkpoints");
    hooks.evaluate = make_match_evaluate_hook(factory, settings);
    return hooks;
}

/*
{
  "責務": {
    "test_two_generations": "実対局で2世代を通し、sample・評価局数・直前の公式モデルを確かめる"
  },
  "引数": {
    "root": "作業directory"
  }
}
*/
void test_two_generations(const std::filesystem::path& root) {
    const ArtifactReference untrained{"official-initial", std::string(kUntrainedModelVersion)};
    OneGenerationRunner first(make_config(root, 1, untrained), make_hooks(root));
    const auto state = first.run();
    check(state.status == GenerationStatus::completed, "gen1 completed: " + state.error_message);
    if (state.status != GenerationStatus::completed) {
        return;
    }
    const auto samples = kadoka::training_sample::load_json_lines(state.dataset_ref);
    check(samples.size() == kGames * kPlies, "gen1 has one sample per move");
    check(state.candidate_evaluation && state.candidate_evaluation->games == kGames, "gen1 candidate games");
    check(state.champion_evaluation && state.champion_evaluation->games == kGames, "gen1 champion games");

    // 候補の checkpoint を読む Engine で次の世代を指す（直前の公式モデルは学習前）。
    auto config = make_config(root, 2, *state.candidate);
    config.initial_previous_champion = untrained;
    OneGenerationRunner second(config, make_hooks(root));
    const auto next = second.run();
    check(next.status == GenerationStatus::completed, "gen2 completed: " + next.error_message);
}

/*
{
  "責務": {
    "test_config_hash_mismatch_and_resume": "config_hash の違う checkpoint を拒否して失敗を残し、置き換え後に同じ段階から再開する"
  },
  "引数": {
    "root": "作業directory"
  }
}
*/
void test_config_hash_mismatch_and_resume(const std::filesystem::path& root) {
    kadoka::trainer_v1::TrainerV1 other(kadoka::trainer_v1::KeyMode::position_only);
    kadoka::training::CheckpointManager manager(root / "other", kTrainerPeriodicKeep);
    const auto path = kadoka::trainer_v1::save_trainer_checkpoint(manager, other, "dataset");
    const ArtifactReference champion{"official-other", path.string()};

    OneGenerationRunner runner(make_config(root, 3, champion), make_hooks(root));
    const auto failed = runner.run();
    check(failed.status == GenerationStatus::failed && failed.error_stage == "selfplay",
          "mismatched config_hash fails at selfplay");

    auto hooks = make_hooks(root);
    hooks.selfplay = make_match_selfplay_hook(
        [inner = make_trainer_v1_engine_factory()](const ArtifactReference& model,
                                                   const kadoka::shogi::Position& initial, std::uint64_t seed) {
            return inner({model.id, std::string(kUntrainedModelVersion)}, initial, seed);
        },
        root / "selfplay", MatchSettings{kGames, kPlies, kadoka::shogi::Position::startpos()});
    OneGenerationRunner resumed(make_config(root, 3, champion), hooks);
    const auto after = resumed.run();
    check(after.status == GenerationStatus::failed && after.error_stage == "evaluate",
          "resume passes selfplay and train, then rejects the champion at evaluate");
    check(after.failure_count == 2, "failure count is kept across resume");
}

/*
{
  "責務": {
    "test_invalid_settings": "対局数0を拒否する"
  }
}
*/
void test_invalid_settings() {
    bool rejected = false;
    try {
        MatchSettings settings;
        settings.games = 0;
        (void)make_match_evaluate_hook(make_trainer_v1_engine_factory(), settings);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "zero games is rejected");
}

} // namespace

/*
{
  "責務": {
    "main": "全検査を実行する"
  },
  "戻り値": {
    "exit_code": "0 は全件合格、1 は失敗あり"
  }
}
*/
int main() {
    const auto root =
        std::filesystem::temp_directory_path() /
        ("kadoka-official-match-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    try {
        test_two_generations(root);
        test_config_hash_mismatch_and_resume(root);
        test_invalid_settings();
    } catch (const std::exception& error) {
        ++g_failures;
        std::cerr << "FAILED: " << error.what() << '\n';
    }
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    return g_failures == 0 ? 0 : 1;
}
