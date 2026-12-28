#include "kadoka/ai_package/posix_process_launcher.hpp"
#include "kadoka/ai_package/sandboxed_runner.hpp"
#include "kadoka/mine_fox/experiment.hpp"
#include "kadoka/mine_fox/player_adapter.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::mine_fox;

namespace {

/*
{
  "責務": { "check": "Release build でも検証を省略せず失敗を報告する" },
  "引数": { "condition": "検証結果", "message": "失敗時の説明" },
  "エラー": { "std::runtime_error": "condition が false" }
}
*/
void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(std::string("mine-fox package check failed: ") + message);
    }
}

/*
{
  "責務": { "check_legal_action": "行動 JSON が開始局面の合法手であることを確かめる" },
  "引数": { "action_json": "行動 JSON" },
  "エラー": { "std::runtime_error": "move でない、または合法でない" }
}
*/
void check_legal_action(const std::string& action_json) {
    const runtime::PlayerAction action = runtime::deserialize_player_action(action_json);
    check(runtime::apply_player_action(Position::startpos(), action).result.status ==
                  runtime::ActionResultStatus::Accepted &&
              action.type == runtime::PlayerActionType::Move,
          "action must be a legal move");
}

/*
{
  "責務": { "test_player_adapter": "Player API の観測から合法手を返し、合法手が無ければ投了を返すことを確かめる" }
}
*/
void test_player_adapter() {
    FoxEngine engine(std::make_shared<ExperienceStore>());
    const auto observe = [](const Position& position) {
        return runtime::serialize_player_observation(runtime::make_player_observation(position));
    };
    check_legal_action(answer_player_observation(engine, observe(Position::startpos())));
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    check(generate_legal_moves(mated).empty(), "fixture must be mate");
    check(runtime::deserialize_player_action(answer_player_observation(engine, observe(mated))).type ==
              runtime::PlayerActionType::Resign,
          "no legal move must resign");
}

/*
{
  "責務": { "test_experiment": "学習前を含む世代行が出て、経験が増え、不正出力が無いことを確かめる" }
}
*/
void test_experiment() {
    auto store = std::make_shared<ExperienceStore>();
    GenerationExperimentConfig config;
    config.generations = 2;
    config.eval_games = 2;
    config.training.self_play.games = 2;
    config.training.self_play.max_plies = 20;
    config.eval_limits.max_plies = 20;
    FoxEngine opponent(std::make_shared<ExperienceStore>());
    const auto rows = run_generation_experiment(store, opponent, config, Position::startpos());
    check(rows.size() == 3 && rows[0].metrics.experiences == 0, "row 0 must be untrained");
    check(rows[2].generation == 2 && rows[2].metrics.experiences > rows[1].metrics.experiences,
          "training must accumulate");
    check(rows[2].comparison.games == 2 && rows[2].comparison.fox_illegal == 0, "fox must play legally");
    check(format_experiment_tsv(rows).starts_with("generation\t"), "tsv header");
}

/*
{
  "責務": { "test_sandboxed_package": "権限宣言が有効で、SandboxedRunner 経由の実行ファイルが合法手を返すことを確かめる" },
  "処理": [
    "観測と checkpoint を作業ディレクトリに書き、POSIX の launcher で起動する",
    "試験環境に隔離 backend が無いため、NullSandboxBackend と未隔離の明示許可を使う"
  ],
  "引数": { "executable": "kadoka_mine_fox の絶対パス" }
}
*/
void test_sandboxed_package(const std::string& executable) {
    namespace fs = std::filesystem;
    const fs::path work = fs::current_path() / "mine_fox_package_work";
    fs::create_directories(work);
    const std::string observation = (work / "observation.json").string();
    const std::string checkpoint = (work / "checkpoint.tsv").string();
    std::ofstream(observation, std::ios::binary)
        << runtime::serialize_player_observation(runtime::make_player_observation(Position::startpos()));
    std::ofstream(checkpoint, std::ios::binary) << serialize_checkpoint(ExperienceStore{});

    const ai_package::ManifestPermissions manifest = make_fox_package_manifest(observation, checkpoint);
    check(ai_package::validate_manifest_permissions(manifest).empty(), "manifest must be valid");
#ifndef _WIN32
    ai_package::SandboxLaunchConfig launch;
    launch.executable = executable;
    launch.arguments = {"play", "--observation", observation, "--checkpoint", checkpoint};
    launch.working_directory = work.string();
    ai_package::SandboxedRunnerOptions options;
    options.allow_unisolated = true;
    const ai_package::NullSandboxBackend backend({.allow_unenforced_policy = true});
    ai_package::PosixProcessLauncher launcher;
    ai_package::SandboxedRunner runner(backend, launcher, manifest, launch, options);
    const auto report = runner.run();
    if (report.outcome != ai_package::RunnerOutcome::completed) {
        std::fprintf(stderr, "outcome=%d message=%s stderr=%s\n", static_cast<int>(report.outcome),
                     report.message.c_str(), report.standard_error.text.c_str());
    }
    check(report.outcome == ai_package::RunnerOutcome::completed, "package must complete");
    std::string output = report.standard_output.text;
    while (!output.empty() && output.back() == '\n') {
        output.pop_back();
    }
    check_legal_action(output);
    check(report.standard_error.text.find("\"position_key\"") != std::string::npos, "trace on stderr");
#else
    static_cast<void>(executable);
#endif
    fs::remove_all(work);
}

} // namespace

/*
{
  "責務": { "main": "全検査を実行する" },
  "引数": { "argc": "2 を期待する", "argv": "kadoka_mine_fox のパス" },
  "戻り値": { "status": "成功 0、失敗 1" }
}
*/
int main(int argc, char** argv) {
    try {
        check(argc == 2, "executable path is required");
        test_player_adapter();
        test_experiment();
        test_sandboxed_package(argv[1]);
    } catch (const std::exception& error) {
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
    return 0;
}
