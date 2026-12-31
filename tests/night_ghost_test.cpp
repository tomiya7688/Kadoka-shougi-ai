#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/night_ghost/night_ghost.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::night_ghost;
namespace best = kadoka::best;

namespace {

// {
//   責務: [slide: 盤上の移動の手を作る],
//   引数: [ff: 出発の筋] [fr: 出発の段] [tf: 到着の筋] [tr: 到着の段],
//   戻り値: [移動の手]
// }
Move slide(int ff, int fr, int tf, int tr) {
    Move move{};
    move.from = Square{static_cast<std::uint8_t>(ff), static_cast<std::uint8_t>(fr)};
    move.to = Square{static_cast<std::uint8_t>(tf), static_cast<std::uint8_t>(tr)};
    return move;
}

// {
//   責務: [drop_pawn: 歩を打つ手を作る],
//   引数: [file: 打つ筋] [rank: 打つ段],
//   戻り値: [歩を打つ手]
// }
Move drop_pawn(int file, int rank) {
    Move move{};
    move.to = Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
    move.drop_piece = PieceType::Pawn;
    return move;
}

// {
//   責務: [play: 局面に手を指して履歴へ追加する],
//   引数: [history: 対局の局面履歴] [move: 指す手],
//   戻り値: [なし]
// }
void play(std::vector<Position>& history, const Move& move) {
    history.push_back(history.back().after_move(move));
}

// {
//   責務: [expect: 条件が偽なら失敗メッセージを出して終了する],
//   引数: [condition: 検査する条件] [message: 失敗時の説明],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", message);
        std::abort();
    }
}

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手ならtrue]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [test_phase_boundaries: 夜昼の切替と初期位相・周期・検証を確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_phase_boundaries() {
    NightGhostConfig config{};
    for (unsigned turn = 0; turn < 5; ++turn) {
        expect(phase_of(config, turn) == Phase::Night, "default phase starts with night");
    }
    for (unsigned turn = 5; turn < 10; ++turn) {
        expect(phase_of(config, turn) == Phase::Day, "default phase switches to day after 5 turns");
    }
    expect(phase_of(config, 10) == Phase::Night, "default phase returns to night after 10 turns");

    NightGhostConfig shifted{};
    shifted.phase_offset_turns = 2;
    expect(phase_of(shifted, 2) == Phase::Night, "offset keeps the 3rd turn in night");
    expect(phase_of(shifted, 3) == Phase::Day, "offset moves the day boundary");

    NightGhostConfig day_first{};
    day_first.start_with_night = false;
    expect(phase_of(day_first, 0) == Phase::Day, "start_with_night=false starts with day");

    NightGhostConfig broken{};
    broken.period_turns = 0;
    bool threw = false;
    try {
        (void)phase_of(broken, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "period_turns 0 is rejected");
}

// {
//   責務: [test_tracking_initial_and_move: 初期配置の駒IDと移動による位置の更新を確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_tracking_initial_and_move() {
    std::vector<Position> history{Position::startpos()};
    expect(track_pieces(history).pieces.size() == 40, "startpos tracks 40 pieces");
    play(history, slide(7, 7, 7, 6));
    const TrackerState state = track_pieces(history);
    const int id = state.occupant[5U * 9U + 6U]; // 7六（段-1）*9 + （筋-1）
    expect(id >= 0, "moved pawn keeps an identity on its new square");
    const PieceIdentity& pawn = state.pieces[static_cast<std::size_t>(id)];
    expect(pawn.home == (Square{7, 7}), "moved pawn keeps its initial square as home");
    expect(state.own_turns[0] == 1U && state.own_turns[1] == 0U, "own turn count follows the mover");
}

// {
//   責務: [test_night_outward_and_seed: 夜の外出優先と seed による同順位選択の再現を確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_night_outward_and_seed() {
    std::vector<Position> history{Position::startpos()};
    NightGhostConfig config{};
    config.seed = 12345U;
    const MoveDecision first = decide_move(history.back(), history, config);
    expect(first.phase == Phase::Night, "black starts in night");
    expect(first.reason == MoveReason::NightOutward, "night prefers moves away from home");
    expect(first.tie_count > 1U, "several equal outward moves exist at startpos");
    const MoveDecision again = decide_move(history.back(), history, config);
    expect(same_move(first.move, again.move), "same seed reproduces the same move");
    expect(action_log_line(first) == action_log_line(again), "same seed reproduces the same log");
}

// {
//   責務: [test_white_direction_is_reversed: 後手の前進が段の増加として扱われることを確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_white_direction_is_reversed() {
    std::vector<Position> history{Position::startpos()};
    play(history, slide(7, 7, 7, 6));
    const MoveDecision decision = decide_move(history.back(), history, NightGhostConfig{});
    expect(decision.phase == Phase::Night, "white starts in night");
    expect(decision.reason == MoveReason::NightOutward, "white also goes outward at night");
    expect(decision.move.to.rank > decision.move.from->rank, "white forward is toward higher ranks");
}

// {
//   責務: [test_day_homeward_returns_piece: 昼に住処へ戻る手を選ぶことを確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_day_homeward_returns_piece() {
    NightGhostConfig config{};
    config.period_turns = 1;
    config.start_with_night = false;
    std::vector<Position> history{Position::startpos()};
    play(history, slide(3, 9, 4, 8)); // 先手の銀を出す
    play(history, slide(3, 3, 3, 4)); // 後手
    play(history, slide(2, 7, 2, 6)); // 先手（銀以外も動かす）
    play(history, slide(3, 4, 3, 5)); // 後手
    const MoveDecision decision = decide_move(history.back(), history, config);
    expect(decision.phase == Phase::Day, "black is in day at its third turn");
    expect(decision.reason == MoveReason::DayHomeward, "day prefers returning moves");
    expect(decision.move.from == (Square{4, 8}) && decision.move.to == (Square{3, 9}),
           "the silver returns to its home square");
    expect(decision.piece_id.has_value(), "returning move has a tracked piece");
    expect(speech_for(Phase::Day, MoveReason::DayHomeward) == "おうちにかえるの", "day homeward speech");
}

// {
//   責務: [test_day_fallback_when_stranded: 帰る手が無い昼は合法手で代替し理由と台詞を残すことを確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_day_fallback_when_stranded() {
    NightGhostConfig config{};
    config.start_with_night = false;
    std::vector<Position> history{Position::startpos()};
    const MoveDecision decision = decide_move(history.back(), history, config);
    expect(decision.phase == Phase::Day, "day starts when start_with_night is false");
    expect(decision.reason == MoveReason::FallbackNoPreferred, "no returning move falls back to a legal move");
    expect(speech_for(Phase::Day, MoveReason::FallbackNoPreferred) == "かえれない……", "stranded speech");
}

// {
//   責務: [test_capture_ends_identity_and_drop_creates_new: 捕獲でIDが終わり、打ちで新IDと住処ができることを確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_capture_ends_identity_and_drop_creates_new() {
    // 先手の飛車が5五の後手の歩を取る局面
    std::vector<Position> history{Position::from_sfen("4k4/9/9/9/4p4/9/9/4R4/4K4 b - 1")};
    play(history, slide(5, 8, 5, 5));
    TrackerState state = track_pieces(history);
    int dead_white = 0;
    for (const PieceIdentity& piece : state.pieces) {
        if (piece.owner == Color::White && !piece.alive) {
            ++dead_white;
            expect(!piece.square.has_value(), "captured piece has no square");
        }
    }
    expect(dead_white == 1, "the captured pawn identity ends");
    const int rook = state.occupant[(5U - 1U) + (5U - 1U) * 9U];
    expect(rook >= 0 && state.pieces[static_cast<std::size_t>(rook)].home == (Square{5, 8}),
           "the capturing rook keeps its home");

    // 後手が玉を逃がし、先手が取った歩を打つ
    play(history, slide(5, 1, 4, 2));
    play(history, drop_pawn(7, 5));
    state = track_pieces(history);
    const PieceIdentity& dropped = state.pieces.back();
    expect(state.pieces.size() == 5U, "the drop adds one identity to the four initial pieces");
    expect(dropped.owner == Color::Black && dropped.home == (Square{7, 5}), "dropped piece home is the drop square");
    expect(dropped.alive && dropped.square.has_value() && *dropped.square == (Square{7, 5}),
           "dropped piece stands on its square");
    expect(state.own_turns[0] == 2U, "capture and drop count as two black turns");
}

// {
//   責務: [test_no_legal_move_is_rejected: 合法手が無い局面（詰み）を拒否することを確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_no_legal_move_is_rejected() {
    // 後手の飛車が9筋から王手し、後手の金が8九と8八を塞ぐ詰みの局面
    const Position mated = Position::from_sfen("r3k4/9/9/9/9/9/9/2g6/K8 b - 1");
    std::vector<Position> history{mated};
    bool threw = false;
    try {
        (void)decide_move(mated, history, NightGhostConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "a position without legal moves is rejected");
}

// {
//   責務: [test_engine_and_registry: Engineの履歴検査と Registry への登録を確かめる],
//   引数: [なし],
//   戻り値: [なし]
// }
void test_engine_and_registry() {
    NightGhostEngine engine(NightGhostConfig{});
    expect(engine.name() == "night_ghost", "engine name");
    expect(engine.history_aware(), "engine uses history");

    std::vector<Position> history{Position::startpos()};
    play(history, slide(7, 7, 7, 6));
    const Position start = Position::startpos();
    const SearchRequest mismatch{start, SearchLimits{}, SearchHistoryView{history}};
    bool threw = false;
    try {
        (void)engine.search(mismatch);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "history must end at the searched position");

    const SearchRequest request{history.back(), SearchLimits{}, SearchHistoryView{history}};
    const SearchResult result = engine.search(request);
    expect(result.info.find("night_ghost phase=night") == 0U, "engine info starts with the action log");
    expect(result.nodes > 0U, "engine reports the legal move count");

    best::ParticipantRegistry registry;
    const NightGhostConfig config{};
    const best::ParticipantId id = register_night_ghost_participant(registry, config);
    const best::Participant* found = registry.find(id);
    expect(found != nullptr && found->family == "night_ghost", "registered participant is found");
    expect(best::validate_participant(*found).empty(), "registered participant is valid");
    threw = false;
    try {
        (void)register_night_ghost_participant(registry, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "the same configuration cannot be registered twice");
}

} // namespace

int main() {
    test_phase_boundaries();
    test_tracking_initial_and_move();
    test_night_outward_and_seed();
    test_white_direction_is_reversed();
    test_day_homeward_returns_piece();
    test_day_fallback_when_stranded();
    test_capture_ends_identity_and_drop_creates_new();
    test_no_legal_move_is_rejected();
    test_engine_and_registry();
    return 0;
}
