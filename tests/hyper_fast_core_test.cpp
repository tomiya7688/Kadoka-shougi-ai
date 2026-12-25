#undef NDEBUG
#include "kadoka/hyper_fast/hyper_fast.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <string>
#include <thread>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::hyper_fast;

namespace {

// C++ の動的確保の回数。hot loop の確保 0 を確かめるために数える
std::atomic<std::uint64_t> g_new_calls{0};

} // namespace

/*
{
  "責務": { "operator new": "確保の回数を数えるための置き換え" },
  "引数": { "size": "確保するバイト数" },
  "戻り値": { "pointer": "確保した領域" }
}
*/
void* operator new(std::size_t size) {
    g_new_calls.fetch_add(1, std::memory_order_relaxed);
    void* pointer = std::malloc(size == 0 ? 1 : size);
    if (pointer == nullptr) {
        throw std::bad_alloc();
    }
    return pointer;
}

/*
{
  "責務": { "operator delete": "operator new の置き換えに対応する解放" },
  "引数": { "pointer": "解放する領域" }
}
*/
void operator delete(void* pointer) noexcept {
    std::free(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept {
    std::free(pointer);
}

namespace {

/*
{
  "責務": { "contains": "合法手の中に着手があるかを返す" },
  "引数": { "moves": "合法手", "move": "探す着手" },
  "戻り値": { "found": "あれば true" }
}
*/
bool contains(const std::vector<Move>& moves, const Move& move) {
    for (const Move& m : moves) {
        if (m.from == move.from && m.to == move.to && m.drop_piece == move.drop_piece && m.promote == move.promote) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "run_fixed": "固定 work unit で探索し、結果を返す" },
  "引数": { "sfen": "局面", "units": "work unit の上限" },
  "戻り値": { "outcome": "探索結果" }
}
*/
HyperFastOutcome run_fixed(const std::string& sfen, std::uint64_t units) {
    HyperFastConfig config;
    config.fixed_work_units = units;
    HyperFastRunner runner(config);
    const Position position = Position::from_sfen(sfen);
    const Position single[1] = {position};
    return runner.run(position, std::span<const Position>(single, 1), SearchLimits{}, nullptr);
}

/*
{
  "責務": { "test_abi_and_params": "ABI の版・コアの版・プリセットの検証" },
  "処理": ["版が固定値", "未知のプリセットは拒否", "未知の preset_id は Runner が例外にする"]
}
*/
void test_abi_and_params() {
    assert(hf_abi_version() == HF_ABI_VERSION);
    assert(std::string(hf_core_version()) == HF_CORE_VERSION);
    hf_params params{};
    assert(hf_params_preset(&params, 0) == 0);
    assert(hf_params_preset(&params, 1) == 0);
    assert(params.preset_id == 1);
    assert(hf_params_preset(&params, 2) == -1);
    bool rejected = false;
    try {
        HyperFastConfig bad;
        bad.preset_id = 9;
        HyperFastRunner runner(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": { "test_conversion": "局面・着手の変換が正本と往復で一致することを確かめる" },
  "処理": ["開始局面と序盤の局面の全合法手が往復で一致", "駒コードと持ち駒の写し"]
}
*/
void test_conversion() {
    const char* sfens[] = {"lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
                           "lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49"};
    for (const char* sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        for (const Move& move : generate_legal_moves(position)) {
            const Move back = from_core_move(to_core_move(move));
            assert(back.from == move.from && back.to == move.to && back.drop_piece == move.drop_piece &&
                   back.promote == move.promote);
        }
    }
    const hf_position start = to_core_position(Position::startpos());
    assert(start.side == 0);
    assert(start.board[0] == (2 | HF_COLOR_WHITE_BIT) || start.board[0] != 0);
    // 先手の玉は 5 筋 9 段（添字 76）
    assert((start.board[76] & 15) == 8 && (start.board[76] & HF_COLOR_WHITE_BIT) == 0);
    assert((start.board[4] & 15) == 8 && (start.board[4] & HF_COLOR_WHITE_BIT) != 0);
    const hf_position hand = to_core_position(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2Pr 1"));
    assert(hand.hands[0][0] == 2 && hand.hands[1][6] == 1);
}

/*
{
  "責務": { "test_eval_sign": "FastScore が手番側視点で符号を持つことを確かめる" },
  "処理": ["対称な開始局面は 0", "先手が飛車得なら先手番で正、後手番で負"]
}
*/
void test_eval_sign() {
    HyperFastRunner runner;
    const hf_position start = to_core_position(Position::startpos());
    assert(hf_static_eval(runner.core(), &start) == 0);
    const hf_position black = to_core_position(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1"));
    const hf_position white = to_core_position(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w R 1"));
    assert(hf_static_eval(runner.core(), &black) > 500);
    assert(hf_static_eval(runner.core(), &white) < -500);
    assert(hf_static_eval(runner.core(), &black) == -hf_static_eval(runner.core(), &white));
}

/*
{
  "責務": { "test_phase0_fallback": "scan の前でも合法な best_so_far があり、合法手が 1 つ・0 件の扱いが正しいことを確かめる" },
  "処理": ["begin 直後の best は合法手の先頭", "1 手なら single_move で即返す", "0 手なら no_moves"]
}
*/
void test_phase0_fallback() {
    HyperFastRunner runner;
    const Position position = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(position);
    std::vector<hf_move> moves;
    for (const Move& m : legal) {
        moves.push_back(to_core_move(m));
    }
    const hf_position converted = to_core_position(position);
    assert(hf_begin(runner.core(), &converted, moves.data(), static_cast<std::uint32_t>(moves.size())) == 0);
    hf_snapshot snapshot{};
    hf_snapshot_get(runner.core(), &snapshot);
    assert(snapshot.work_units == 0 && snapshot.top_count == 0);
    assert(snapshot.best.from == moves[0].from && snapshot.best.to == moves[0].to);
    assert(snapshot.legal_count == legal.size());
    assert(snapshot.stop_reason == HF_STOP_NONE);

    assert(hf_begin(runner.core(), &converted, moves.data(), 1) == 0);
    hf_limits limits{};
    assert(hf_run(runner.core(), &limits, &snapshot) == HF_STOP_SINGLE_MOVE);
    assert(snapshot.best.to == moves[0].to && snapshot.confidence == 1000);

    assert(hf_begin(runner.core(), &converted, moves.data(), 0) == 0);
    assert(hf_run(runner.core(), &limits, &snapshot) == HF_STOP_NO_MOVES);
    assert(hf_begin(runner.core(), &converted, moves.data(), HF_MAX_MOVES + 1) == -1);
}

/*
{
  "責務": { "test_anytime_invariant": "任意の work unit で止めても、best は合法で、TopK・Score・Confidence が取れ、単調に進むことを確かめる" },
  "処理": ["work unit を 1 から順に増やし、run を再開しながら観測する", "best は常に合法手", "work_units・scanned は減らない", "scan が終わるまで top は採点済みの候補だけ"]
}
*/
void test_anytime_invariant() {
    HyperFastRunner runner;
    const Position position =
        Position::from_sfen("lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49");
    const std::vector<Move> legal = generate_legal_moves(position);
    std::vector<hf_move> moves;
    for (const Move& m : legal) {
        moves.push_back(to_core_move(m));
    }
    const hf_position converted = to_core_position(position);
    assert(hf_begin(runner.core(), &converted, moves.data(), static_cast<std::uint32_t>(moves.size())) == 0);
    std::uint64_t previous_work = 0;
    std::uint32_t previous_scanned = 0;
    bool saw_update = false;
    for (std::uint64_t units = 1; units <= 400; ++units) {
        hf_limits limits{};
        limits.max_work_units = units;
        hf_snapshot snapshot{};
        const std::uint32_t reason = hf_run(runner.core(), &limits, &snapshot);
        assert(reason == HF_STOP_WORK_LIMIT || reason == HF_STOP_CONVERGED);
        assert(contains(legal, from_core_move(snapshot.best)));
        assert(snapshot.work_units >= previous_work && snapshot.scanned >= previous_scanned);
        assert(snapshot.top_count <= HF_TOPN && snapshot.top_count <= snapshot.scanned);
        assert(snapshot.confidence >= 0 && snapshot.confidence <= 1000);
        for (std::uint32_t i = 1; i < snapshot.top_count; ++i) {
            assert(snapshot.top[i - 1].score >= snapshot.top[i].score);
        }
        if (snapshot.top_count > 0) {
            assert(snapshot.top[0].score == snapshot.score);
        }
        saw_update = saw_update || snapshot.candidate_updates > 0;
        previous_work = snapshot.work_units;
        previous_scanned = snapshot.scanned;
        if (reason == HF_STOP_CONVERGED) {
            break;
        }
    }
    assert(saw_update);
    hf_snapshot final_snapshot{};
    hf_snapshot_get(runner.core(), &final_snapshot);
    assert(final_snapshot.scan_done == 1 && final_snapshot.probes > 0 && final_snapshot.active_k > 0);
}

/*
{
  "責務": { "test_stop_time_selection": "任意の work 上限で止めた時の手の選び方（順位表の先頭、同点は合法手の添字が小さい方、採点済みの候補だけ）が規則どおりか確かめる（Issue #503）" },
  "処理": ["局面ごとに work 上限を段階的に増やして hf_run で止める", "best は合法手で、順位表の先頭（rank 0）と一致する", "採点済みの候補（添字 < scanned）は先頭より点が低いか、同点で添字が大きい", "converged で止まった時点で終える"],
  "副作用": { "runner": "hf_run で探索を進める" }
}
*/
void test_stop_time_selection() {
    const char* const sfens[] = {
        "lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49",
        "4k4/9/9/4g4/4p4/9/9/9/4R1K2 b - 1",
    };
    const std::uint64_t limits_table[] = {1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144, 233, 400};
    for (const char* sfen : sfens) {
        HyperFastRunner runner;
        const Position position = Position::from_sfen(sfen);
        const std::vector<Move> legal = generate_legal_moves(position);
        std::vector<hf_move> moves;
        for (const Move& m : legal) {
            moves.push_back(to_core_move(m));
        }
        const hf_position converted = to_core_position(position);
        assert(hf_begin(runner.core(), &converted, moves.data(), static_cast<std::uint32_t>(moves.size())) == 0);
        for (const std::uint64_t units : limits_table) {
            hf_limits limits{};
            limits.max_work_units = units;
            hf_snapshot snapshot{};
            const std::uint32_t reason = hf_run(runner.core(), &limits, &snapshot);
            assert(reason == HF_STOP_WORK_LIMIT || reason == HF_STOP_CONVERGED);
            assert(contains(legal, from_core_move(snapshot.best)));
            if (snapshot.top_count == 0) {
                continue;
            }
            hf_entry top{};
            assert(hf_candidate_by_rank(runner.core(), 0, &top) == 0);
            assert(move_to_usi(from_core_move(top.move)) == move_to_usi(from_core_move(snapshot.best)));
            assert(top.score == snapshot.score);
            for (std::uint32_t index = 0; index < snapshot.scanned; ++index) {
                hf_entry entry{};
                std::int32_t initial_rank = 0;
                std::int32_t final_rank = 0;
                assert(hf_candidate_by_index(runner.core(), index, &entry, &initial_rank, &final_rank) == 0);
                assert(entry.score <= top.score);
                if (entry.score == top.score) {
                    assert(index >= top.index);
                }
            }
            if (reason == HF_STOP_CONVERGED) {
                break;
            }
        }
    }
}

/*
{
  "責務": { "test_tactics": "取れる駒を取り、守られた歩に飛車を捨てないことを確かめる" },
  "処理": ["無防備な金を取る", "守られた歩を飛車で取る手は選ばない"]
}
*/
void test_tactics() {
    const HyperFastOutcome free_gold = run_fixed("4k4/9/9/9/9/9/4g4/9/4R1K2 b - 1", 500);
    assert(move_to_usi(free_gold.result.best_move) == "5i5g");
    const HyperFastOutcome defended = run_fixed("4k4/9/9/4g4/4p4/9/9/9/4R1K2 b - 1", 500);
    assert(move_to_usi(defended.result.best_move) != "5i5e");
}

/*
{
  "責務": { "test_determinism_and_work_limit": "同じ fixed work なら同じ手・同じ telemetry になり、上限で止まることを確かめる" },
  "処理": ["2 回の探索の手・work・probes・best_changes が一致", "小さい上限は work_limit、十分大きければ converged"]
}
*/
void test_determinism_and_work_limit() {
    const std::string sfen = "lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49";
    const HyperFastOutcome first = run_fixed(sfen, 70);
    const HyperFastOutcome second = run_fixed(sfen, 70);
    assert(move_to_usi(first.result.best_move) == move_to_usi(second.result.best_move));
    assert(first.snapshot.work_units == second.snapshot.work_units && first.snapshot.work_units == 70);
    assert(first.snapshot.probes == second.snapshot.probes);
    assert(first.snapshot.best_changes == second.snapshot.best_changes);
    assert(first.snapshot.rank_changes == second.snapshot.rank_changes);
    assert(first.stop == "work_limit");
    const HyperFastOutcome converged = run_fixed(sfen, 1000000);
    assert(converged.stop == "converged");
    assert(converged.snapshot.work_units < 1000000);
    // scan_only（emergency）は cheap scan の完了で止まる
    HyperFastConfig config;
    config.scan_only = true;
    HyperFastRunner runner(config);
    const Position position = Position::from_sfen(sfen);
    const Position single[1] = {position};
    const HyperFastOutcome emergency =
        runner.run(position, std::span<const Position>(single, 1), SearchLimits{}, nullptr);
    assert(emergency.snapshot.scan_done == 1 && emergency.snapshot.candidate_updates == 0);
    assert(contains(emergency.legal_moves, emergency.result.best_move));
}

/*
{
  "責務": { "test_deadline_and_cancel": "hard deadline と中断の後も、合法な best_so_far を返すことを確かめる" },
  "処理": ["time_limit 0 は fallback の合法手", "hard_deadline_ms=1 は時間で止まる", "中断旗が立っていれば cancel", "別スレッドから中断しても合法手"]
}
*/
void test_deadline_and_cancel() {
    const Position position =
        Position::from_sfen("lns3gnl/rg1k1+B1b1/p3p3p/2pp3p1/1p1P1p3/P1P3P2/1Ps1PPNPP/4G1R1L/LNSK1GS2 b P 49");
    const Position single[1] = {position};
    const std::vector<Move> legal = generate_legal_moves(position);
    HyperFastRunner runner;
    SearchLimits zero;
    zero.time_limit = std::chrono::milliseconds(0);
    const HyperFastOutcome none = runner.run(position, std::span<const Position>(single, 1), zero, nullptr);
    assert(none.stop == "deadline" && contains(legal, none.result.best_move));

    HyperFastConfig capped;
    capped.fixed_work_units = 100000000;
    capped.hard_deadline_ms = 1;
    HyperFastRunner capped_runner(capped);
    const auto begin = std::chrono::steady_clock::now();
    const HyperFastOutcome timed =
        capped_runner.run(position, std::span<const Position>(single, 1), SearchLimits{}, nullptr);
    assert(std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(500));
    assert(contains(legal, timed.result.best_move));

    std::atomic<std::int32_t> cancel{1};
    const HyperFastOutcome cancelled =
        runner.run(position, std::span<const Position>(single, 1), SearchLimits{}, &cancel);
    assert(cancelled.stop == "cancel" && contains(legal, cancelled.result.best_move));

    HyperFastEngine engine;
    for (int round = 0; round < 50; ++round) {
        engine.clear_cancel();
        std::thread canceller([&engine, round] {
            std::this_thread::sleep_for(std::chrono::microseconds(round * 7));
            engine.request_cancel();
        });
        const SearchResult result = engine.search(position, SearchLimits{});
        canceller.join();
        assert(contains(legal, result.best_move));
    }
}

/*
{
  "責務": { "test_no_allocation_in_hot_loop": "hf_begin から hf_run までの間に C++ の動的確保が 0 回であることを確かめる" },
  "処理": ["確保回数を数えて前後を比べる"]
}
*/
void test_no_allocation_in_hot_loop() {
    HyperFastRunner runner;
    const Position position = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(position);
    std::vector<hf_move> moves;
    for (const Move& m : legal) {
        moves.push_back(to_core_move(m));
    }
    const hf_position converted = to_core_position(position);
    hf_limits limits{};
    limits.max_work_units = 100000;
    limits.deadline_ns = hf_now_ns() + 1000000000ULL;
    hf_snapshot snapshot{};
    const std::uint64_t before = g_new_calls.load();
    assert(hf_begin(runner.core(), &converted, moves.data(), static_cast<std::uint32_t>(moves.size())) == 0);
    (void)hf_run(runner.core(), &limits, &snapshot);
    hf_snapshot_get(runner.core(), &snapshot);
    const std::uint64_t after = g_new_calls.load();
    assert(after == before);
    assert(snapshot.work_units > 0);
}

/*
{
  "責務": { "test_history_and_terminal": "履歴の検証と終端局面の扱いを確かめる" },
  "処理": ["履歴が空・末尾不一致は例外", "詰み局面は着手なしで terminal", "合法手が上限を超えない"]
}
*/
void test_history_and_terminal() {
    HyperFastEngine engine;
    assert(engine.history_aware());
    assert(engine.name() == "hyper_fast");
    const Position position = Position::startpos();
    const SearchRequest empty_history{position, SearchLimits{}, SearchHistoryView{}};
    bool rejected = false;
    try {
        (void)engine.search(empty_history);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
    const Position other = position.after_move(generate_legal_moves(position).front());
    const Position wrong[1] = {other};
    const SearchRequest mismatch{position, SearchLimits{}, SearchHistoryView{std::span<const Position>(wrong, 1)}};
    rejected = false;
    try {
        (void)engine.search(mismatch);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
    // 後手玉が詰んでいる局面
    const Position mated = Position::from_sfen("8k/8G/9/9/9/9/9/9/K7R w - 1");
    const Position history[1] = {mated};
    HyperFastRunner runner;
    const HyperFastOutcome outcome = runner.run(mated, std::span<const Position>(history, 1), SearchLimits{}, nullptr);
    assert(outcome.stop == "terminal" && outcome.legal_moves.empty());
}

/*
{
  "責務": { "test_many_positions_are_legal": "多様な局面で、どの予算でも返す手が必ず合法であることを確かめる" },
  "処理": ["ランダム対局の局面を作り、work unit と時間の両方の予算で検査する"]
}
*/
void test_many_positions_are_legal() {
    std::uint64_t state = 12345;
    const auto next = [&state](std::size_t count) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<std::size_t>((state >> 33) % count);
    };
    HyperFastRunner runner;
    for (int game = 0; game < 6; ++game) {
        Position position = Position::startpos();
        for (int ply = 0; ply < 120; ++ply) {
            const std::vector<Move> legal = generate_legal_moves(position);
            if (legal.empty()) {
                break;
            }
            for (const std::int64_t ms : {0, 1}) {
                SearchLimits limits;
                limits.time_limit = std::chrono::milliseconds(ms);
                const Position single[1] = {position};
                const HyperFastOutcome outcome =
                    runner.run(position, std::span<const Position>(single, 1), limits, nullptr);
                assert(contains(legal, outcome.result.best_move));
            }
            SearchLimits work;
            work.node_limit = 20 + static_cast<std::uint64_t>(ply);
            const Position single[1] = {position};
            const HyperFastOutcome outcome = runner.run(position, std::span<const Position>(single, 1), work, nullptr);
            assert(contains(legal, outcome.result.best_move));
            position = position.after_move(legal[next(legal.size())]);
        }
    }
}

} // namespace

/*
{
  "責務": { "main": "Hyper Fast の C コアの試験を順に実行する" },
  "戻り値": { "exit_code": "失敗すれば assert で異常終了、成功なら 0" }
}
*/
int main() {
    test_abi_and_params();
    test_conversion();
    test_eval_sign();
    test_phase0_fallback();
    test_anytime_invariant();
    test_stop_time_selection();
    test_tactics();
    test_determinism_and_work_limit();
    test_deadline_and_cancel();
    test_no_allocation_in_hot_loop();
    test_history_and_terminal();
    test_many_positions_are_legal();
    return 0;
}
