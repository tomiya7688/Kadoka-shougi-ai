#undef NDEBUG
#include "kadoka/judge.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/process_ai_backend.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <cassert>
#include <chrono>
#include <iostream>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

/*
{
  "責務": { "main": "かどかの外部プロセス Player が Runtime の契約（IllegalMove なら局面不変で同一手番に再要求）で動くことを確かめる" },
  "処理": [
    "かどかを PersistentProcessAIBackend（Script）で起動する",
    "相手は合法手の先頭を指す",
    "かどかの手番では run_ai_turn を IllegalMove が出る間は同じ局面で呼び直す",
    "IllegalMove が実際に起き、局面が変わらず、受理された手だけで対局が進み、GameJudge が履歴を受け入れることを確かめる"
  ],
  "引数": { "argv[1]": "python の実行ファイル", "argv[2]": "kadoka_runtime_player.py のパス" },
  "戻り値": { "code": "成功 0。失敗は assert" }
}
*/
int main(int argc, char** argv) {
    assert(argc >= 3);
    PersistentProcessBackendConfig config;
    config.kind = AIBackendKind::Script;
    config.name = "obake-kadoka";
    config.executable = argv[1];
    config.arguments = {argv[2], "--seed", "7"};
    config.response_timeout = std::chrono::milliseconds(5000);
    PersistentProcessAIBackend backend(config);

    GameJudge judge;
    unsigned illegal = 0;
    unsigned kadoka_moves = 0;
    for (int ply = 0; ply < 80 && judge.judge().status == JudgeStatus::Ongoing; ++ply) {
        if (judge.current().side_to_move() == Color::Black) {
            const std::string before = judge.current().to_sfen();
            bool applied = false;
            for (int attempt = 0; attempt < 400 && !applied; ++attempt) {
                const TurnResult turn = run_ai_turn(backend, judge.current());
                if (turn.status == TurnStatus::IllegalMove) {
                    ++illegal;
                    assert(judge.current().to_sfen() == before);
                    continue;
                }
                assert(turn.status == TurnStatus::MoveApplied);
                judge.apply(turn.search_result->best_move);
                applied = true;
                ++kadoka_moves;
            }
            assert(applied);
        } else {
            judge.apply(judge.legal_moves().front());
        }
    }
    assert(kadoka_moves >= 10);
    assert(illegal > 0);
    std::cout << "kadoka_moves=" << kadoka_moves << " illegal=" << illegal << "\n";
    return 0;
}
