#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/mine_fox/fox_league.hpp"
#include "kadoka/mine_fox/fox_package.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/runtime/process_ai_backend.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::mine_fox;

namespace {

/*
{
  "責務": { "check": "Release build でも省略せず検証する" },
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
  "責務": { "is_legal": "着手が局面の合法手かを調べる" },
  "引数": { "position": "局面", "move": "着手" },
  "戻り値": { "legal": "合法なら true" }
}
*/
bool is_legal(const Position& position, const Move& move) {
    for (const Move& candidate : generate_legal_moves(position)) {
        if (move_to_usi(candidate) == move_to_usi(move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "test_player_api_and_protocol": "Player API と行プロトコルの着手・投了・拒否を確かめる" }
}
*/
void test_player_api_and_protocol() {
    FoxEngine engine(std::make_shared<ExperienceStore>(), FoxEngineConfig{});
    const Position start = Position::startpos();
    const std::string observation =
        runtime::serialize_player_observation(runtime::make_player_observation(start, runtime::PlayerClock{}));
    const runtime::PlayerAction action = runtime::deserialize_player_action(decide_player_action(engine, observation));
    check(action.type == runtime::PlayerActionType::Move && action.move && is_legal(start, *action.move),
          "player api returns a legal move");

    const std::string mated = "4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1";
    std::istringstream input("request 1\nsfen " + mated + "\ntime_ms -1\nend\nrequest 2\ninteraction " +
                             "mutual_impasse_offer\nsfen " + mated + "\nend\n");
    std::ostringstream output;
    std::ostringstream trace;
    check(serve_process_protocol(input, output, engine, &trace) == 2, "two requests");
    check(output.str().find("result 1\naction resign\n") == 0, "terminal position resigns");
    check(output.str().find("result 2\nagreement decline\nend\n") != std::string::npos, "agreement is declined");
    check(trace.str().empty(), "no trace without a move");

    for (const char* broken : {"hello\n", "request x\nsfen s\nend\n", "request 1\nend\n", "request 1\nsfen s\n"}) {
        std::istringstream bad(broken);
        std::ostringstream ignored;
        bool rejected = false;
        try {
            serve_process_protocol(bad, ignored, engine);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "broken request is rejected");
    }
}

/*
{
  "責務": { "test_external_process": "checkpoint を読む実行ファイルを外部プロセス backend で動かす" },
  "引数": { "executable": "kadoka_mine_fox_ai のパス" }
}
*/
void test_external_process(const std::string& executable) {
    const std::filesystem::path checkpoint = "mine_fox_package_test.checkpoint";
    const std::filesystem::path trace = "mine_fox_package_test.trace";
    std::filesystem::remove(trace);
    auto store = std::make_shared<ExperienceStore>("pkg-v1");
    SelfPlayConfig training;
    training.games = 1;
    training.max_plies = 20;
    run_self_play(store, training, Position::startpos());
    save_checkpoint_file(*store, checkpoint);
    check(serialize_checkpoint(load_checkpoint_file(checkpoint)) == serialize_checkpoint(*store), "file round trip");
    {
        runtime::PersistentProcessBackendConfig config;
        config.executable = executable;
        config.arguments = {"--checkpoint", checkpoint.string(), "--trace", trace.string()};
        runtime::PersistentProcessAIBackend backend(config);
        const Position start = Position::startpos();
        for (int round = 0; round < 2; ++round) {
            const SearchResult result = backend.decide(start, SearchLimits{});
            check(result.action == EngineAction::Move && is_legal(start, result.best_move), "process move is legal");
        }
        // 持ち駒のある局面（打つ手を含む）でも合法手が返る
        const Position hand = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
        check(is_legal(hand, backend.decide(hand, SearchLimits{}).best_move), "process handles hand pieces");
    }
    std::ifstream traced(trace);
    const std::string text{std::istreambuf_iterator<char>(traced), std::istreambuf_iterator<char>()};
    check(text.find("pkg-v1") != std::string::npos, "trace records the checkpoint version");
    std::filesystem::remove(checkpoint);
    std::filesystem::remove(trace);
}

/*
{
  "責務": { "test_manifest": "権限・資源の manifest が検査を通り、権限なし・1コアであることを確かめる" },
  "引数": { "path": "manifest のパス" }
}
*/
void test_manifest(const std::string& path) {
    std::ifstream file(path);
    check(static_cast<bool>(file), "manifest exists");
    const std::string json{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const auto manifest = ai_package::deserialize_manifest_permissions(json);
    check(manifest.permissions.empty() && manifest.resources.size() == 1, "no permission, one resource");
}

/*
{
  "責務": { "test_experiment": "世代ごとの記録と TSV、固定 seed の再現性を確かめる" }
}
*/
void test_experiment() {
    ExperimentConfig config;
    config.generations = 2;
    config.self_play.games = 1;
    config.self_play.max_plies = 30;
    config.limits.max_plies = 30;
    std::string first;
    for (int round = 0; round < 2; ++round) {
        auto store = std::make_shared<ExperienceStore>();
        FoxEngine opponent(std::make_shared<ExperienceStore>(), FoxEngineConfig{});
        const std::vector<GenerationRecord> records =
            run_generation_experiment(store, opponent, config, Position::startpos());
        check(records.size() == 2 && records[1].generation == 2, "two generations");
        check(records[1].metrics.experiences > records[0].metrics.experiences, "experience grows");
        check(records[0].comparison.games == config.evaluation_games, "evaluation games");
        const std::string tsv = experiment_to_tsv(records);
        check(round == 0 || tsv == first, "fixed seed reproduces the experiment");
        first = tsv;
    }
}

} // namespace

/*
{
  "責務": { "main": "実行口のテストを実行する" },
  "引数": { "argc": "3 が必要", "argv": "実行ファイルと manifest のパス" },
  "戻り値": { "exit_code": "成功なら 0、失敗なら 1" }
}
*/
int main(int argc, char** argv) {
    try {
        check(argc == 3, "executable and manifest paths are required");
        test_player_api_and_protocol();
        test_external_process(argv[1]);
        test_manifest(argv[2]);
        test_experiment();
    } catch (const std::exception& error) {
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
    return 0;
}
