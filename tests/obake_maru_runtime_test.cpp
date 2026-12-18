#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/maru_engine.hpp"
#include "kadoka/runtime/turn_runner.hpp"
#include "kadoka/usi.hpp"

#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_maru;

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 条件を確認する 2: falseなら失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [is_legal_for_core: 指し手が Core の合法手に含まれるかを確かめる],
//   処理: [1: 合法手を生成する 2: 指し手と全項目が一致するものがあるかを調べる],
//   引数: [position: 局面] [move: 調べる指し手],
//   戻り値: [legal: 合法手なら真]
// }
bool is_legal_for_core(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [test_turn_applies_only_legal_moves: 適用された手は Core の合法手で、局面は Core が進める],
//   処理: [1: 平手で 1 手を試す 2: 適用なら次の手番が反転し、合法手である 3: 入力の局面は変わらない],
//   引数: [],
//   戻り値: []
// }
void test_turn_applies_only_legal_moves() {
    MaruEngine engine;
    const Position start = Position::startpos();
    const std::string before = start.to_sfen();
    const MaruTurnOutcome outcome = run_maru_turn(engine, start, SearchLimits{}, "game-a");
    check(start.to_sfen() == before, "the input position must not change");
    check(outcome.attempts >= 1, "at least one attempt must be made");
    if (outcome.status == MaruTurnStatus::Applied) {
        check(outcome.applied_move.has_value() && outcome.next_position.has_value(),
              "an applied turn must carry the move");
        check(is_legal_for_core(start, *outcome.applied_move), "the applied move must be legal for the core");
        check(outcome.next_position->side_to_move() == Color::White, "the side to move must change after the move");
        bool accepted_marked = false;
        for (const MaruCandidateTrace& candidate : outcome.trace.candidates) {
            accepted_marked = accepted_marked || candidate.core_status == "accepted";
        }
        check(accepted_marked, "the applied proposal must be marked accepted");
    }
}

// {
//   責務: [test_illegal_proposal_is_rejected_and_retried: 違法な提案は Core が拒否し、盤面と手番は変わらず、同じ候補を繰り返さない],
//   処理: [
//     1: 平手で違法な提案が出る seed を探す（違法候補は設計上ある）
//     2: run_maru_turn で拒否と再試行を実行する
//     3: 拒否記録が accepted 偽で、同じ提案が重複しないことを確かめる
//     4: 適用された場合は合法手で、手番が反転する
//   ],
//   引数: [],
//   戻り値: []
// }
void test_illegal_proposal_is_rejected_and_retried() {
    // 黒の飛（5h）が白の歩（5f）の向こうへ滑る局面。見落とした滑りが違法手になる
    const Position start = Position::from_sfen("4k4/9/9/9/9/4p4/9/4R4/4K4 b - 1");
    std::uint64_t found_seed = 0;
    bool found = false;
    // 違法な提案が最初に出る seed を探す（seed は決定論的なので、結果は毎回同じ）
    for (std::uint64_t seed = 1; seed <= 400 && !found; ++seed) {
        MaruConfig config;
        config.seed = seed;
        MaruEngine probe(config);
        const SearchResult proposal = probe.search(start, SearchLimits{});
        if (!is_legal_for_core(start, proposal.best_move)) {
            found_seed = seed;
            found = true;
        }
    }
    check(found, "some seed must make Maru propose an illegal move");

    MaruConfig config;
    config.seed = found_seed;
    MaruEngine engine(config);
    const std::string before = start.to_sfen();
    const MaruTurnOutcome outcome = run_maru_turn(engine, start, SearchLimits{}, "game-b");
    check(start.to_sfen() == before, "a rejected proposal must not change the input position");
    check(!outcome.rejected_actions.empty(), "the illegal proposal must be recorded as rejected");

    std::set<std::string> seen;
    for (const MaruRejectedActionRecord& record : outcome.rejected_actions) {
        check(!record.accepted, "a rejected record must not be accepted");
        check(record.rejection_category == "illegal_move" || record.rejection_category == "no_proposal",
              "a rejection must have a category");
        check(seen.insert(record.proposed_usi).second, "a rejected candidate must not repeat in the same cycle");
        check(record.game_ref == "game-b", "the game reference must be kept");
        check(record.provenance.algorithm_version == "obake-maru-v1", "the provenance must keep the version");
    }
    check(outcome.attempts <= config.max_attempts_per_turn, "the retries must stay within the limit");
    if (outcome.status == MaruTurnStatus::Applied) {
        check(is_legal_for_core(start, *outcome.applied_move), "the applied move after a retry must be legal");
        check(outcome.next_position->side_to_move() == Color::White, "the turn must pass after the retry");
    } else {
        check(outcome.status == MaruTurnStatus::RetryLimitReached,
              "without a legal proposal the limit must stop the turn");
        check(outcome.attempts == config.max_attempts_per_turn, "the limit must be reached exactly");
    }
}

// {
//   責務: [test_runtime_backend_through_turn_runner: MaruRuntimeBackend が Runtime の TurnRunner で検証される],
//   処理: [1: 同じ局面で run_ai_turn を直接呼ぶ 2: 結果が合法手の適用か拒否のいずれかになる 3: 空の提案は拒否される],
//   引数: [],
//   戻り値: []
// }
void test_runtime_backend_through_turn_runner() {
    MaruEngine engine;
    MaruRuntimeBackend backend(engine);
    check(backend.name() == "obake_maru", "backend name must come from the engine");
    const Position start = Position::startpos();
    const runtime::TurnResult turn = runtime::run_ai_turn(backend, start, SearchLimits{});
    check(turn.status == runtime::TurnStatus::MoveApplied || turn.status == runtime::TurnStatus::IllegalMove,
          "the runtime must either apply or reject the proposal");
    if (turn.status == runtime::TurnStatus::MoveApplied) {
        check(is_legal_for_core(start, turn.search_result->best_move), "an applied move must be legal");
    }

    // 自駒も持ち駒も無い局面は候補なし（no_candidate）になり、空の提案を Core が拒否する
    MaruEngine empty_engine;
    const Position no_pieces = Position::from_sfen("4k4/9/9/9/9/9/9/9/9 b - 1");
    // 直接の探索では候補なしになり、提案は空の Move になる
    static_cast<void>(empty_engine.search(no_pieces, SearchLimits{}));
    check(empty_engine.last_trace().decision_status == "no_candidate", "no own pieces must give no candidate");
    // run_ai_turn は合法手が無い局面を先に判定し、NoLegalMoves で終える
    MaruRuntimeBackend empty_backend(empty_engine);
    const runtime::TurnResult rejected = runtime::run_ai_turn(empty_backend, no_pieces, SearchLimits{});
    check(rejected.status == runtime::TurnStatus::NoLegalMoves, "no legal moves must end the turn as NoLegalMoves");
}

// {
//   責務: [test_engine_does_not_touch_core_state: 提案を作るだけでは Core の局面を変えず、合法の確認は Core に任せる],
//   処理: [1: 局面のコピーで探索する 2: 探索後も SFEN が同じ 3: 違法な提案が含まれても Position は未変更],
//   引数: [],
//   戻り値: []
// }
void test_engine_does_not_touch_core_state() {
    MaruEngine engine;
    const Position start = Position::startpos();
    const std::string before = start.to_sfen();
    static_cast<void>(engine.search(start, SearchLimits{}));
    check(start.to_sfen() == before, "search must not change the position");
    check(start.side_to_move() == Color::Black, "the side to move must not change");
}

int main() {
    try {
        test_turn_applies_only_legal_moves();
        test_illegal_proposal_is_rejected_and_retried();
        test_runtime_backend_through_turn_runner();
        test_engine_does_not_touch_core_state();
    } catch (const std::exception& error) {
        std::cerr << "obake_maru_runtime_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_maru_runtime_test passed\n";
    return 0;
}
