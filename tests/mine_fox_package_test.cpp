#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/mine_fox/package_adapter.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/process_ai_backend.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::mine_fox;

namespace {

const char* const kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

/*
{
  "責務": { "is_legal": "手が局面の合法手かを返す" },
  "引数": { "position": "局面", "move": "手" },
  "戻り値": { "legal": "合法なら true" }
}
*/
bool is_legal(const Position& position, const Move& move) {
    const std::vector<Move> legal = generate_legal_moves(position);
    return std::any_of(legal.begin(), legal.end(),
                       [&](const Move& other) { return move_to_usi(other) == move_to_usi(move); });
}

/*
{
  "責務": { "serve": "要求テキストをプロトコルへ通して応答テキストを返す" },
  "引数": { "request": "要求", "trace": "trace を含めるか" },
  "戻り値": { "response": "応答" }
}
*/
std::string serve(const std::string& request, bool trace = false) {
    FoxEngine engine(std::make_shared<ExperienceStore>());
    std::istringstream input(request);
    std::ostringstream output;
    serve_package(input, output, engine, trace);
    return output.str();
}

/*
{
  "責務": { "test_player_api": "Player API の観測から合法手を返し、終局では投了することを確認する" }
}
*/
void test_player_api() {
    FoxEngine engine(std::make_shared<ExperienceStore>());
    const Position start = Position::from_sfen(kStartSfen);
    const runtime::PlayerAction action = decide_player_action(engine, runtime::make_player_observation(start));
    assert(action.type == runtime::PlayerActionType::Move);
    assert(action.move && is_legal(start, *action.move));

    // 後手玉が詰んでいる局面では投了する。
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    assert(generate_legal_moves(mated).empty());
    const runtime::PlayerAction resigned = decide_player_action(engine, runtime::make_player_observation(mated));
    assert(resigned.type == runtime::PlayerActionType::Resign);
}

/*
{
  "責務": { "test_protocol": "着手・打ち駒・合意・投了・trace・不正入力の応答を確認する" }
}
*/
void test_protocol() {
    const std::string request = std::string("request 1\nsfen ") + kStartSfen + "\ntime_ms -1\nend\n";
    const std::string response = serve(request);
    assert(response.rfind("result 1\nmove normal ", 0) == 0);
    assert(response == serve(request));
    assert(serve(request, true).find("\"position_key\"") != std::string::npos);

    // 先手玉は王手を受けて動けず、金を打つ合駒だけが合法な局面。
    const std::string drop_sfen = "4r3k/9/9/9/9/9/3g1g3/3p1p3/3pKp3 b G 1";
    const Position drop_position = Position::from_sfen(drop_sfen);
    const std::vector<Move> legal = generate_legal_moves(drop_position);
    if (!legal.empty() && std::all_of(legal.begin(), legal.end(), [](const Move& m) { return m.is_drop(); })) {
        assert(serve("request 2\nsfen " + drop_sfen + "\nend\n").rfind("result 2\nmove drop G 5 ", 0) == 0);
    } else {
        assert(false && "drop-only fixture is wrong");
    }

    assert(serve(std::string("request 3\ninteraction mutual_impasse_offer\nsfen ") + kStartSfen + "\nend\n") ==
           "result 3\nagreement decline\nend\n");
    assert(serve("request 4\nsfen 4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1\nend\n") == "result 4\naction resign\nend\n");

    for (const char* broken : {"hello\n", "request 1\nend\n", "request 1\nsfen x\n"}) {
        bool rejected = false;
        try {
            static_cast<void>(serve(broken));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }
}

/*
{
  "責務": { "test_process": "実行ファイルを外部プロセス backend から起動し、checkpoint を読んで指すことを確認する" },
  "引数": { "executable": "kadoka_mine_fox_ai のパス" }
}
*/
void test_process(const std::string& executable) {
    const std::string path = "mine_fox_package_test.checkpoint";
    {
        std::ofstream file(path, std::ios::binary);
        file << serialize_checkpoint(ExperienceStore("package-test"));
    }
    runtime::PersistentProcessBackendConfig config;
    config.name = std::string(kFoxRegistryId);
    config.executable = executable;
    config.arguments = {"--checkpoint", path, "--seed", "7", "--trace"};
    {
        runtime::PersistentProcessAIBackend backend(config);
        const Position start = Position::from_sfen(kStartSfen);
        for (int count = 0; count < 2; ++count) {
            const SearchResult result = backend.decide(start, SearchLimits{});
            assert(result.action == EngineAction::Move);
            assert(is_legal(start, result.best_move));
            assert(result.info.find("\"model_version\":\"package-test\"") != std::string::npos);
        }
    }
    std::remove(path.c_str());
}

/*
{
  "責務": { "test_manifest": "同梱する権限 manifest が schema の検査を通り、1 コアだけを要求することを確認する" },
  "引数": { "path": "manifest のパス" }
}
*/
void test_manifest(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    const std::string json{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const auto manifest = ai_package::deserialize_manifest_permissions(json);
    assert(manifest.permissions.empty());
    assert(manifest.resources.size() == 1);
}

} // namespace

/*
{
  "責務": { "main": "AI Package と Player API の統合を確認する" },
  "引数": { "argc": "3", "argv": "実行ファイルと manifest のパス" },
  "戻り値": { "code": "成功 0" }
}
*/
int main(int argc, char** argv) {
    assert(argc == 3);
    test_player_api();
    test_protocol();
    test_process(argv[1]);
    test_manifest(argv[2]);
    std::cout << "mine_fox_package_test: OK\n";
    return 0;
}
