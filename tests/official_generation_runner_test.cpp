#include "kadoka/official/generation_runner.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::best::ArtifactReference;
using kadoka::best::deserialize_champion_gate_decision;
using kadoka::best::EvaluationSummary;
using kadoka::best::GateDecisionKind;
using kadoka::official::EvaluationPair;
using kadoka::official::GenerationContext;
using kadoka::official::GenerationOutcome;
using kadoka::official::GenerationStage;
using kadoka::official::GenerationState;
using kadoka::official::GenerationStatus;
using kadoka::official::OneGenerationRunner;
using kadoka::official::RunnerConfig;
using kadoka::official::RunnerHooks;

int failures = 0;

/*
{
  "責務": {
    "check": "条件が偽なら失敗件数を増やし、場所を標準エラーへ出す"
  },
  "引数": {
    "condition": "検査する条件", "where": "失敗箇所の名前"
  },
  "副作用": [
    "失敗時に標準エラーへ出力し、failures を1増やす"
  ]
}
*/
void check(bool condition, const std::string& where) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << where << '\n';
    }
}

/*
{
  "責務": {
    "EvaluationSummary 作成": "テスト用の評価集計を作る"
  },
  "引数": {
    "id": "モデルID", "games": "対局数", "wins": "勝ち数", "losses": "負け数", "draws": "引き分け数", "rating": "rating"
  },
  "戻り値": {
    "summary": "作成した評価集計"
  }
}
*/
EvaluationSummary make_summary(const std::string& id, std::uint64_t games, std::uint64_t wins, std::uint64_t losses,
                               std::uint64_t draws, double rating) {
    EvaluationSummary summary;
    summary.model = ArtifactReference{id, "v1"};
    summary.games = games;
    summary.wins = wins;
    summary.losses = losses;
    summary.draws = draws;
    summary.rating = rating;
    return summary;
}

/*
{
  "責務": {
    "TestHooks": "呼び出し回数を数え、失敗を注入できる外部処理の組を保持する"
  },
  "フィールド": {
    "selfplay_calls・train_calls・evaluate_calls": "各フックの呼び出し回数 / fail_train_times: 学習を失敗させる残り回数 / candidate_games・candidate_wins・candidate_losses: 候補の対局内訳"
  }
}
*/
struct TestHooks {
    int selfplay_calls = 0;
    int train_calls = 0;
    int evaluate_calls = 0;
    int fail_train_times = 0;
    std::uint64_t candidate_games = 100;
    std::uint64_t candidate_wins = 70;
    std::uint64_t candidate_losses = 20;

    /*
    {
      "責務": {
        "make": "このテスト用の外部処理の組を作る"
      },
      "戻り値": {
        "hooks": "参照先が本オブジェクトのフック一式"
      },
      "副作用": [
        "フックは呼ばれるたびに本オブジェクトの回数を更新する"
      ]
    }
    */
    RunnerHooks make() {
        RunnerHooks hooks;
        hooks.selfplay = [this](const GenerationContext&) {
            ++selfplay_calls;
            return std::string("dataset-1");
        };
        hooks.train = [this](const GenerationContext&, const std::string&) {
            ++train_calls;
            if (fail_train_times > 0) {
                --fail_train_times;
                throw std::runtime_error("simulated train failure");
            }
            return std::string("checkpoint-1");
        };
        hooks.evaluate = [this](const GenerationContext&, const ArtifactReference&) {
            ++evaluate_calls;
            EvaluationPair pair;
            pair.champion = make_summary("champion", 100, 40, 50, 10, 1500.0);
            pair.candidate = make_summary("official-gen-1", candidate_games, candidate_wins, candidate_losses,
                                          candidate_games - candidate_wins - candidate_losses, 1600.0);
            return pair;
        };
        return hooks;
    }
};

/*
{
  "責務": {
    "make_config": "テスト用の設定を作る（既定は score_rate_and_rating_margin で、対局数の下限は10）"
  },
  "引数": {
    "root": "作業ディレクトリ"
  },
  "戻り値": {
    "config": "保存先を root 以下にした設定"
  }
}
*/
RunnerConfig make_config(const std::filesystem::path& root) {
    RunnerConfig config;
    config.state_path = root / "state.json";
    config.decision_path = root / "decision.json";
    config.generation = 1;
    config.initial_champion = ArtifactReference{"champion", "v1"};
    config.thresholds.min_games_champion = 10;
    config.thresholds.min_games_candidate = 10;
    config.thresholds.min_score_rate = 0.5;
    config.thresholds.min_rating_margin = 0.0;
    return config;
}

/*
{
  "責務": {
    "test_promote": "候補が条件を満たすと公式が差し替わり、決定が保存され、完了後は再実行しないことを確認する"
  },
  "引数": {
    "root": "作業ディレクトリ"
  }
}
*/
void test_promote(const std::filesystem::path& root) {
    TestHooks counters;
    const RunnerConfig config = make_config(root);
    const GenerationState state = OneGenerationRunner(config, counters.make()).run();

    check(state.status == GenerationStatus::completed, "promote: completed");
    check(state.outcome == GenerationOutcome::promoted, "promote: outcome promoted");
    check(state.champion.id == "official-gen-1", "promote: champion replaced by candidate");
    check(state.champion.version == "checkpoint-1", "promote: champion version is checkpoint id");
    check(state.previous_champion.id == config.initial_champion.id &&
              state.previous_champion.version == config.initial_champion.version,
          "promote: previous champion keeps the replaced champion");
    check(counters.selfplay_calls == 1 && counters.train_calls == 1 && counters.evaluate_calls == 1,
          "promote: each stage runs once");
    check(std::filesystem::exists(config.decision_path), "promote: decision file is saved");
    if (std::filesystem::exists(config.decision_path)) {
        std::ifstream input(config.decision_path, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        const auto decision = deserialize_champion_gate_decision(text);
        check(decision.decision == GateDecisionKind::promote, "promote: saved decision is promote");
    }

    // 完了済みの世代は、フックを呼ばずに保存済みの結果を返すこと。
    const GenerationState again = OneGenerationRunner(config, counters.make()).run();
    check(again.status == GenerationStatus::completed && again.champion.id == "official-gen-1",
          "promote: completed state is returned as-is");
    check(counters.selfplay_calls == 1 && counters.train_calls == 1 && counters.evaluate_calls == 1,
          "promote: rerun does not call hooks");
}

/*
{
  "責務": {
    "test_keep_champion": "候補の得点率が足りない時は公式を据え置くことを確認する"
  },
  "引数": {
    "root": "作業ディレクトリ"
  }
}
*/
void test_keep_champion(const std::filesystem::path& root) {
    TestHooks counters;
    counters.candidate_wins = 30;
    counters.candidate_losses = 60;
    const GenerationState state = OneGenerationRunner(make_config(root), counters.make()).run();

    check(state.status == GenerationStatus::completed, "keep: completed");
    check(state.outcome == GenerationOutcome::kept_champion, "keep: outcome kept_champion");
    check(state.champion.id == "champion", "keep: champion is unchanged");
}

/*
{
  "責務": {
    "test_needs_more_games": "候補の対局数が下限に満たない時は公式を据え置き、追加対局の結果を返すことを確認する"
  },
  "引数": {
    "root": "作業ディレクトリ"
  }
}
*/
void test_needs_more_games(const std::filesystem::path& root) {
    TestHooks counters;
    counters.candidate_games = 5;
    counters.candidate_wins = 4;
    counters.candidate_losses = 1;
    const GenerationState state = OneGenerationRunner(make_config(root), counters.make()).run();

    check(state.status == GenerationStatus::completed, "needs_more_games: completed");
    check(state.outcome == GenerationOutcome::needs_more_games, "needs_more_games: outcome");
    check(state.champion.id == "champion", "needs_more_games: champion is unchanged");
}

/*
{
  "責務": {
    "test_failure_resume": "学習が失敗した世代は失敗段階を記録し、再実行で失敗段階から再開して完了することを確認する"
  },
  "引数": {
    "root": "作業ディレクトリ"
  }
}
*/
void test_failure_resume(const std::filesystem::path& root) {
    TestHooks counters;
    counters.fail_train_times = 1;
    const RunnerConfig config = make_config(root);

    const GenerationState failed = OneGenerationRunner(config, counters.make()).run();
    check(failed.status == GenerationStatus::failed, "resume: first run failed");
    check(failed.next_stage == GenerationStage::train, "resume: failed stage is kept as next stage");
    check(failed.error_stage == "train", "resume: failed stage name is recorded");
    check(failed.error_message == "simulated train failure", "resume: failure message is recorded");
    check(failed.failure_count == 1, "resume: failure count is 1");
    check(counters.selfplay_calls == 1, "resume: selfplay ran before train failed");

    // 保存された状態を読み直して、失敗段階と記録が復元されること。
    const GenerationState stored = kadoka::official::deserialize_generation_state([&] {
        std::ifstream input(config.state_path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    }());
    check(stored.status == GenerationStatus::failed && stored.next_stage == GenerationStage::train,
          "resume: stored state keeps failed stage");
    check(stored.dataset_ref == "dataset-1", "resume: stored dataset reference is kept");

    const GenerationState resumed = OneGenerationRunner(config, counters.make()).run();
    check(resumed.status == GenerationStatus::completed, "resume: second run completed");
    check(resumed.outcome == GenerationOutcome::promoted, "resume: promoted after resume");
    check(counters.selfplay_calls == 1, "resume: selfplay is not rerun");
    check(counters.train_calls == 2, "resume: train is retried once");
    check(counters.evaluate_calls == 1, "resume: evaluate runs once");
}

/*
{
  "責務": {
    "test_gate_rejects_input": "ゲートが入力を拒否した時は失敗として残し、修正後に評価を再実行せず再開できることを確認する"
  },
  "引数": {
    "root": "作業ディレクトリ"
  }
}
*/
void test_gate_rejects_input(const std::filesystem::path& root) {
    TestHooks counters;
    RunnerConfig config = make_config(root);
    config.thresholds.min_games_champion = 0;
    const GenerationState rejected = OneGenerationRunner(config, counters.make()).run();

    check(rejected.status == GenerationStatus::failed, "gate: rejected input fails the generation");
    check(rejected.error_stage == "gate", "gate: failure is at gate stage");
    check(rejected.next_stage == GenerationStage::gate, "gate: gate is kept for resume");
    check(counters.evaluate_calls == 1, "gate: evaluate ran once");

    config.thresholds.min_games_champion = 10;
    const GenerationState fixed = OneGenerationRunner(config, counters.make()).run();
    check(fixed.status == GenerationStatus::completed && fixed.outcome == GenerationOutcome::promoted,
          "gate: resumed with fixed thresholds");
    check(counters.evaluate_calls == 1, "gate: evaluate is not rerun on resume");
}

/*
{
  "責務": {
    "test_invalid_setup": "設定の不備と、壊れた・別世代の状態ファイルを拒否することを確認する"
  },
  "引数": {
    "root": "作業ディレクトリ"
  }
}
*/
void test_invalid_setup(const std::filesystem::path& root) {
    TestHooks counters;
    RunnerConfig empty_path = make_config(root);
    empty_path.state_path.clear();
    bool rejected = false;
    try {
        OneGenerationRunner runner(empty_path, counters.make());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "invalid: empty state path is rejected");

    RunnerHooks missing;
    rejected = false;
    try {
        OneGenerationRunner runner(make_config(root), missing);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "invalid: missing hooks are rejected");

    const RunnerConfig config = make_config(root);
    {
        std::ofstream output(config.state_path, std::ios::binary | std::ios::trunc);
        output << "{\"format\":\"kadoka.official_generation_state\",\"version\":2";
    }
    rejected = false;
    try {
        (void)OneGenerationRunner(config, counters.make()).run();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "invalid: broken state file is not silently replaced");

    // 別の世代の状態は、設定の世代と違うため拒否すること。
    GenerationState other;
    other.generation = 2;
    other.status = GenerationStatus::failed;
    other.next_stage = GenerationStage::train;
    other.champion = ArtifactReference{"champion", "v1"};
    {
        std::ofstream output(config.state_path, std::ios::binary | std::ios::trunc);
        output << kadoka::official::serialize_generation_state(other);
    }
    rejected = false;
    try {
        (void)OneGenerationRunner(config, counters.make()).run();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "invalid: state of another generation is rejected");
}

/*
{
  "責務": {
    "test_state_round_trip": "状態JSONの往復で値が保たれ、矛盾した段階と状態の組を拒否することを確認する"
  }
}
*/
void test_state_round_trip() {
    GenerationState state;
    state.generation = 3;
    state.status = GenerationStatus::running;
    state.next_stage = GenerationStage::gate;
    state.outcome = GenerationOutcome::none;
    state.champion = ArtifactReference{"champion", "v9"};
    state.dataset_ref = "dataset \"quoted\"\n";
    state.checkpoint_id = "checkpoint-9";
    state.candidate = ArtifactReference{"official-gen-3", "checkpoint-9"};
    EvaluationSummary champion = make_summary("champion", 100, 40, 50, 10, 1500.5);
    champion.metrics["max_time_forfeit"] = 0.25;
    state.champion_evaluation = champion;
    state.candidate_evaluation = make_summary("official-gen-3", 100, 60, 30, 10, 1612.125);
    state.failure_count = 2;
    state.error_stage = "train";
    state.error_message = "boom";

    const GenerationState restored =
        kadoka::official::deserialize_generation_state(kadoka::official::serialize_generation_state(state));
    check(restored.generation == 3 && restored.next_stage == GenerationStage::gate, "round trip: generation and stage");
    check(restored.dataset_ref == state.dataset_ref, "round trip: escaped string is restored");
    check(restored.candidate && restored.candidate->version == "checkpoint-9", "round trip: candidate");
    check(restored.champion_evaluation && restored.champion_evaluation->metrics.at("max_time_forfeit") == 0.25,
          "round trip: metric value");
    check(restored.candidate_evaluation && restored.candidate_evaluation->rating == 1612.125,
          "round trip: rating value");
    check(restored.failure_count == 2 && restored.error_message == "boom", "round trip: failure record");

    bool rejected = false;
    try {
        (void)kadoka::official::deserialize_generation_state(
            "{\"format\":\"kadoka.official_generation_state\",\"version\":2,\"generation\":1,"
            "\"status\":\"completed\",\"next_stage\":\"gate\",\"outcome\":\"none\","
            "\"champion\":{\"id\":\"c\",\"version\":\"v\"},"
            "\"previous_champion\":{\"id\":\"\",\"version\":\"\"},\"dataset_ref\":\"\",\"checkpoint_id\":\"\","
            "\"candidate\":null,\"champion_evaluation\":null,\"candidate_evaluation\":null,"
            "\"failure_count\":0,\"error_stage\":\"\",\"error_message\":\"\"}");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "round trip: completed state at gate stage is rejected");

    rejected = false;
    try {
        std::string text = kadoka::official::serialize_generation_state(state);
        // 現在の版（2）を旧版（1）へ書き換えた文書は、未知の版として拒否すること。
        const std::string from = "\"version\":2";
        text.replace(text.find(from), from.size(), "\"version\":1");
        (void)kadoka::official::deserialize_generation_state(text);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "round trip: unknown version is rejected");
}

} // namespace

int main() {
    const std::filesystem::path root = std::filesystem::current_path() / "official_generation_runner_work";
    try {
        const std::vector<std::pair<std::string, void (*)(const std::filesystem::path&)>> cases = {
            {"promote", test_promote},
            {"keep_champion", test_keep_champion},
            {"needs_more_games", test_needs_more_games},
            {"failure_resume", test_failure_resume},
            {"gate_rejects_input", test_gate_rejects_input},
            {"invalid_setup", test_invalid_setup},
        };
        for (const auto& [name, run_case] : cases) {
            const std::filesystem::path work = root / name;
            std::filesystem::remove_all(work);
            std::filesystem::create_directories(work);
            run_case(work);
        }
        test_state_round_trip();
    } catch (const std::exception& error) {
        std::cerr << "unexpected exception: " << error.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "official_generation_runner_test: all checks passed\n";
    return 0;
}
