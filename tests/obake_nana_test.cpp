#undef NDEBUG
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/obake_nana/obake_nana.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_nana;

namespace {

int failures = 0;

/*
{
  "責務": { "expect": "条件が偽なら失敗を数え、どの検査が落ちたかを標準エラーへ出す" },
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時に出す検査名"
  },
  "副作用": { "failures": "失敗数を 1 増やす" }
}
*/
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", message.c_str());
    }
}

/*
{
  "責務": { "sq": "筋と段から升を作る（筋 1〜9、段 1〜9）" },
  "引数": { "file": "筋", "rank": "段" },
  "戻り値": { "square": "作成した升" }
}
*/
Square sq(std::uint8_t file, std::uint8_t rank) {
    return Square{file, rank};
}

/*
{
  "責務": { "move_from": "移動の合法手を作る" },
  "引数": {
    "from": "移動元",
    "to": "移動先",
    "promote": "成るかどうか"
  },
  "戻り値": { "move": "作成した手" }
}
*/
Move move_from(Square from, Square to, bool promote = false) {
    Move move;
    move.from = from;
    move.to = to;
    move.promote = promote;
    return move;
}

/*
{
  "責務": { "drop_of": "持駒を打つ合法手を作る" },
  "引数": {
    "type": "打つ駒種",
    "to": "打つ升"
  },
  "戻り値": { "move": "作成した打ち手" }
}
*/
Move drop_of(PieceType type, Square to) {
    Move move;
    move.from = std::nullopt;
    move.to = to;
    move.drop_piece = type;
    return move;
}

/*
{
  "責務": { "is_legal": "手が現在の局面の合法手に含まれるかを判定する" },
  "引数": {
    "position": "判定する局面",
    "move": "判定する手"
  },
  "戻り値": { "legal": "合法手なら true" }
}
*/
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "find_tracked": "住処が指定升の追跡駒を探す（検査用）" },
  "引数": {
    "state": "対局状態",
    "home": "住処の升"
  },
  "戻り値": { "piece": "見つかった駒。無ければ null" }
}
*/
const TrackedPiece* find_tracked(const EpisodeState& state, Square home) {
    for (const TrackedPiece& piece : state.pieces) {
        if (piece.home == home) {
            return &piece;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "test_phase_cycle": "周期と初期位相に従い、夜と昼が切り替わることを確かめる" },
  "処理": ["初期夜・周期 5 で 0〜4 は夜、5〜9 は昼、10 は夜になる", "初期昼では反転する", "周期 0 は例外になる"]
}
*/
void test_phase_cycle() {
    ObakeNanaConfig config;
    config.period = 5;
    config.initial_phase = Phase::Night;
    expect(phase_of(0, config) == Phase::Night, "night at own turn 0");
    expect(phase_of(4, config) == Phase::Night, "night at own turn 4");
    expect(phase_of(5, config) == Phase::Day, "day at own turn 5");
    expect(phase_of(9, config) == Phase::Day, "day at own turn 9");
    expect(phase_of(10, config) == Phase::Night, "night again at own turn 10");

    config.initial_phase = Phase::Day;
    expect(phase_of(0, config) == Phase::Day, "initial day inverts phase at turn 0");
    expect(phase_of(5, config) == Phase::Night, "initial day inverts phase at turn 5");

    config.period = 0;
    bool threw = false;
    try {
        (void)phase_of(0, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "period 0 must throw");
}

/*
{
  "責務": { "test_start_state": "初期局面の自分の駒（玉を除く19枚）が ID と住処つきで追跡されることを確かめる" },
  "処理": ["先手の玉を除く 19 枚を追跡する", "初期の住処は出発升と一致する", "初期は夜で 0 手目"]
}
*/
void test_start_state() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const EpisodeState state = build_episode_state(history, ObakeNanaConfig{});
    expect(state.own == Color::Black, "start owner is black");
    expect(state.own_turn == 0, "start own turn is 0");
    expect(state.phase == Phase::Night, "start phase is night");
    expect(state.pieces.size() == 19, "start tracks 19 non-king black pieces");
    expect(state.next_id == 20, "next id follows the 19 initial pieces");
    const TrackedPiece* pawn = find_tracked(state, sq(7, 7));
    expect(pawn != nullptr && pawn->type == PieceType::Pawn && pawn->active, "7g pawn is tracked with home 7g");
}

/*
{
  "責務": { "test_night_excursion": "夜は前進かつ住処から離れる手を選び、台詞と理由を記録することを確かめる" },
  "処理": ["startpos の先手は夜で、住処から離れる前進の歩を選ぶ", "理由は Excursion、台詞は外出の台詞"]
}
*/
void test_night_excursion() {
    ObakeNanaEngine engine;
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    const SearchRequest request{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(request);
    expect(is_legal(start, result.best_move), "night excursion move is legal");
    const ObakeNanaDecision& decision = engine.last_decision();
    expect(decision.reason == MoveReason::Excursion, "night reason is excursion");
    expect(decision.record.line == "おそとにいくの", "night line is the excursion line");
    expect(decision.record.piece_id != 0, "night excursion records a tracked piece");
}

/*
{
  "責務": { "test_day_return": "昼は住処から離れた駒を住処へ戻す手を選ぶことを確かめる" },
  "処理": [
    "先手の銀を 7i から 6h へ出し、後手が 3c3d と指す",
    "period 1 で先手の 1 手目を昼にし、銀を 7i へ戻す手を選ぶ（銀は斜め後退ができる）"
  ]
}
*/
void test_day_return() {
    const Position start = Position::startpos();
    const Position after_silver = start.after_move(move_from(sq(7, 9), sq(6, 8)));
    const Position after_reply = after_silver.after_move(move_from(sq(3, 3), sq(3, 4)));
    const std::vector<Position> history{start, after_silver, after_reply};
    ObakeNanaConfig config;
    config.period = 1;
    ObakeNanaEngine engine(config);
    const SearchRequest request{after_reply, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(request);
    const ObakeNanaDecision& decision = engine.last_decision();
    expect(decision.record.phase == Phase::Day, "day phase at own turn 1 with period 1");
    expect(decision.reason == MoveReason::Return, "day reason is return");
    expect(result.best_move.from.has_value() && *result.best_move.from == sq(6, 8), "return starts from 6h");
    expect(result.best_move.to == sq(7, 9), "return goes back to home 7i");
    expect(decision.record.line == "おうちにかえるの", "return line is the return line");
}

/*
{
  "責務": { "test_cannot_return": "歩が前進して住処が後方になると、昼でも戻らず別の合法手へ fallback することを確かめる" },
  "処理": [
    "先手の 7g 歩を 7f へ進め、後手が 3c3d と指す",
    "period 1 で昼にし、戻れない歩を戻さず CannotReturn の理由を記録する"
  ]
}
*/
void test_cannot_return() {
    const Position start = Position::startpos();
    const Position after_pawn = start.after_move(move_from(sq(7, 7), sq(7, 6)));
    const Position after_reply = after_pawn.after_move(move_from(sq(3, 3), sq(3, 4)));
    const std::vector<Position> history{start, after_pawn, after_reply};
    ObakeNanaConfig config;
    config.period = 1;
    ObakeNanaEngine engine(config);
    const SearchRequest request{after_reply, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(request);
    const ObakeNanaDecision& decision = engine.last_decision();
    expect(is_legal(after_reply, result.best_move), "cannot-return fallback move is legal");
    expect(decision.reason == MoveReason::CannotReturn, "unreturnable pawn gives cannot-return reason");
    expect(decision.record.line == "かえれない……", "cannot-return line is recorded");
    expect(!(result.best_move.from.has_value() && *result.best_move.from == sq(7, 6)), "pawn is not moved back");
}

/*
{
  "責務": { "test_white_direction": "後手の夜の前進は段が増える方向になることを確かめる" },
  "処理": ["先手の 7g7f の後、後手の夜は 3c3d の前進を選ぶ"]
}
*/
void test_white_direction() {
    const Position start = Position::startpos();
    const Position after_black = start.after_move(move_from(sq(7, 7), sq(7, 6)));
    const std::vector<Position> history{start, after_black};
    ObakeNanaEngine engine;
    const SearchRequest request{after_black, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(request);
    expect(is_legal(after_black, result.best_move), "white night move is legal");
    expect(engine.last_decision().reason == MoveReason::Excursion, "white night reason is excursion");
    expect(result.best_move.to.rank > result.best_move.from->rank, "white night move advances toward higher ranks");
}

/*
{
  "責務": { "test_capture_ends_tracking": "相手に捕獲された自分の駒は追跡が終わり active が false になることを確かめる" },
  "処理": [
    "先手の金 5e を、後手の飛 1e が 5e で取る局面を作る",
    "取られた金の追跡は active=false になる"
  ]
}
*/
void test_capture_ends_tracking() {
    const Position start = Position::from_sfen("4k4/9/9/9/4G3r/9/9/9/4K4 b - 1");
    const Position after_king = start.after_move(move_from(sq(5, 9), sq(5, 8)));
    const Position after_capture = after_king.after_move(move_from(sq(1, 5), sq(5, 5)));
    const std::vector<Position> history{start, after_king, after_capture};
    const EpisodeState state = build_episode_state(history, ObakeNanaConfig{});
    const TrackedPiece* gold = find_tracked(state, sq(5, 5));
    expect(gold != nullptr, "captured gold stays in the tracking list");
    expect(gold != nullptr && !gold->active, "captured gold tracking ends");
}

/*
{
  "責務": { "test_drop_creates_new_id": "持駒を打つと打った升を住処とする新しい駒 ID が作られることを確かめる" },
  "処理": ["先手が歩を 5e に打ち、後手が玉を動かす", "打った歩は住処 5e の追跡駒として active になる"]
}
*/
void test_drop_creates_new_id() {
    const Position start = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1");
    const Position after_drop = start.after_move(drop_of(PieceType::Pawn, sq(5, 5)));
    const Position after_reply = after_drop.after_move(move_from(sq(5, 1), sq(5, 2)));
    const std::vector<Position> history{start, after_drop, after_reply};
    const EpisodeState state = build_episode_state(history, ObakeNanaConfig{});
    const TrackedPiece* dropped = find_tracked(state, sq(5, 5));
    expect(dropped != nullptr && dropped->active && dropped->type == PieceType::Pawn, "dropped pawn is tracked at 5e");
    expect(dropped != nullptr && dropped->id != 0, "dropped pawn gets a new id");
}

/*
{
  "責務": { "test_promotion_updates_type": "成った駒は成駒の種類で追跡され、住処は変わらないことを確かめる" },
  "処理": ["先手の歩 5d が 5c で成り、後手が玉を動かす", "追跡駒の種類は成駒になり、住処は 5d のまま"]
}
*/
void test_promotion_updates_type() {
    const Position start = Position::from_sfen("4k4/9/9/4P4/9/9/9/9/4K4 b - 1");
    const Position after_promotion = start.after_move(move_from(sq(5, 4), sq(5, 3), true));
    // 成駒は 5b を守るため、玉は 4a へ逃げる（5b への移動は成駒の利きで非合法になる）
    const Position after_reply = after_promotion.after_move(move_from(sq(5, 1), sq(4, 1)));
    const std::vector<Position> history{start, after_promotion, after_reply};
    const EpisodeState state = build_episode_state(history, ObakeNanaConfig{});
    const TrackedPiece* promoted = find_tracked(state, sq(5, 4));
    expect(promoted != nullptr && promoted->active, "promoted pawn stays tracked");
    expect(promoted != nullptr && promoted->type == PieceType::ProPawn, "promoted pawn type is ProPawn");
    expect(promoted != nullptr && promoted->current == sq(5, 3), "promoted pawn current square is 5c");
}

/*
{
  "責務": { "test_reproducible_self_play": "同じ seed と設定なら同じ手順になり、各手が合法で昼夜の記録が周期と一致することを確かめる" },
  "処理": [
    "startpos から 40 手、同じ設定の Engine で両者を指す",
    "各手は合法で、記録の own_turn と phase は周期の判定と一致する",
    "別の Engine で同じ対局を再現し、最終局面が一致する"
  ]
}
*/
void test_reproducible_self_play() {
    ObakeNanaConfig config;
    config.seed = 7;
    config.period = 5;

    auto play = [&config](std::vector<Position>& history, bool check) {
        ObakeNanaEngine engine(config);
        for (int ply = 0; ply < 40; ++ply) {
            const Position current = history.back();
            const SearchRequest request{current, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
            const SearchResult result = engine.search(request);
            if (!check) {
                history.push_back(current.after_move(result.best_move));
                continue;
            }
            expect(is_legal(current, result.best_move), "self-play move is legal at ply " + std::to_string(ply));
            const ObakeNanaDecision& decision = engine.last_decision();
            std::uint32_t own_turn = 0;
            for (std::size_t index = 0; index + 1 < history.size(); ++index) {
                if (history[index].side_to_move() == current.side_to_move()) {
                    ++own_turn;
                }
            }
            expect(decision.record.own_turn == own_turn,
                   "own turn count matches history at ply " + std::to_string(ply));
            expect(decision.record.phase == phase_of(own_turn, config),
                   "phase matches cycle at ply " + std::to_string(ply));
            history.push_back(current.after_move(result.best_move));
        }
    };

    std::vector<Position> first{Position::startpos()};
    play(first, true);
    std::vector<Position> second{Position::startpos()};
    play(second, false);
    expect(first.back().to_sfen() == second.back().to_sfen(), "same seed reproduces the same game");
}

/*
{
  "責務": { "test_tie_break_varies_with_seed": "同点の最高点候補の中から、seed によって別の手が選ばれることを確かめる" },
  "処理": [
    "平手の初期局面（初期夜）では歩の前進など同点の候補が複数ある",
    "seed を 1 から 20 まで変えて 1 手ずつ選び、選ばれた手の種類が 2 種類以上あることを確かめる",
    "各手が合法手であることも確かめる"
  ]
}
*/
void test_tie_break_varies_with_seed() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    std::set<std::string> chosen;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        ObakeNanaConfig config;
        config.seed = seed;
        ObakeNanaEngine engine(config);
        const SearchRequest request{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
        const SearchResult result = engine.search(request);
        expect(is_legal(start, result.best_move), "tie-break move is legal for seed " + std::to_string(seed));
        chosen.insert(move_to_usi(result.best_move));
    }
    expect(chosen.size() >= 2, "different seeds choose different tied moves");
}

/*
{
  "責務": { "test_rejects_bad_input": "不正な入力（空の履歴・手番の不一致・合法手でない遷移）を例外で拒否することを確かめる" },
  "処理": [
    "空の履歴は std::invalid_argument",
    "手番と違う状態を choose_move へ渡すと std::invalid_argument",
    "合法手で結ばれない 2 局面は std::invalid_argument"
  ]
}
*/
/*
{
  "責務": { "test_home_blocked_uses_neighbour": "住処が他の自駒で塞がれている時、住処の近傍の空き升を帰宅先として戻ることを確かめる" },
  "処理": [
    "先手の銀を 7h に置き、住処 7i には金があって塞がれている手動の対局状態を作る",
    "昼にすると、銀は近傍の空き升 6i か 8i へ斜め後退して戻る手を選ぶ（Return）"
  ]
}
*/
void test_home_blocked_uses_neighbour() {
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/9/2S6/2G1K4 b - 1");
    EpisodeState state;
    state.own = Color::Black;
    state.own_turn = 1;
    state.phase = Phase::Day;
    state.pieces.push_back(TrackedPiece{1, sq(7, 9), sq(7, 8), PieceType::Silver, true});
    state.next_id = 2;
    const ObakeNanaDecision decision = choose_move(position, state, ObakeNanaConfig{});
    expect(decision.reason == MoveReason::Return, "blocked home uses a neighbour as the return target");
    expect(is_legal(position, decision.move), "blocked-home return move is legal");
    expect(decision.move.from.has_value() && *decision.move.from == sq(7, 8), "blocked-home return starts from 7h");
    expect(decision.move.to == sq(6, 9) || decision.move.to == sq(8, 9), "blocked-home return goes to 6i or 8i");
}

/*
{
  "責務": { "test_win_opportunity_preferred": "勝利機会優先が有効なら、詰みになる手を昼夜の行動より先に選ぶことを確かめる" },
  "処理": [
    "後手玉 5a に対し、5b への手が詰みになる局面を作る（先手の飛 9b・金 4c が 5b を支える）",
    "設定が有効なら WinOpportunity を選び、詰みの手（金 4c→5b、または飛 9b→5b の成り）になる",
    "設定が無効なら WinOpportunity を選ばない"
  ]
}
*/
void test_win_opportunity_preferred() {
    // SFEN の筋は 9 から 1 の順。飛は 9b（筋 9・段 2）、金は 4c（筋 4・段 3）、先手玉は 1i
    const Position position = Position::from_sfen("4k4/R8/5G3/9/9/9/9/9/8K b - 1");
    ObakeNanaConfig config;
    config.prefer_win_opportunity = true;
    const EpisodeState state = build_episode_state(std::vector<Position>{position}, config);
    const ObakeNanaDecision decision = choose_move(position, state, config);
    expect(decision.reason == MoveReason::WinOpportunity, "win opportunity reason is recorded");
    // 成った飛（竜）も斜めに利くため 9b→5b の成りも詰みになる。どちらの詰みでも可
    const bool from_gold = decision.move.from.has_value() && *decision.move.from == sq(4, 3);
    const bool from_rook = decision.move.from.has_value() && *decision.move.from == sq(9, 2) && decision.move.promote;
    expect(from_gold || from_rook, "winning move is a mate by the gold or the promoted rook");
    expect(decision.move.to == sq(5, 2), "winning move goes to 5b");

    const ObakeNanaDecision plain = choose_move(position, state, ObakeNanaConfig{});
    expect(plain.reason != MoveReason::WinOpportunity, "win opportunity is not preferred when disabled");
}

/*
{
  "責務": { "test_no_legal_moves_is_terminal": "合法手が無い（詰み）局面では、指す手が無い NoLegalMoves を記録することを確かめる" },
  "処理": ["後手玉 5a が先手の金 5b に詰まされた局面で、後手番の選択は NoLegalMoves になる"]
}
*/
void test_no_legal_moves_is_terminal() {
    const Position mated = Position::from_sfen("4k4/R3G4/9/9/9/9/9/9/8K w - 1");
    const EpisodeState state = build_episode_state(std::vector<Position>{mated}, ObakeNanaConfig{});
    const ObakeNanaDecision decision = choose_move(mated, state, ObakeNanaConfig{});
    expect(generate_legal_moves(mated).empty(), "mated position has no legal moves");
    expect(decision.reason == MoveReason::NoLegalMoves, "mated position records no-legal-moves");
}

/*
{
  "責務": { "test_check_evasion_is_legal": "王手を受けている局面では、Core の合法手（玉の逃げ）だけを選ぶことを確かめる" },
  "処理": [
    "先手玉 5i が後手の飛 5a に王手されている局面を作る",
    "選んだ手は合法手で、玉が 5i から逃げる手になる"
  ]
}
*/
void test_check_evasion_is_legal() {
    const Position position = Position::from_sfen("4r4/9/9/9/9/9/9/9/4K4 b - 1");
    const EpisodeState state = build_episode_state(std::vector<Position>{position}, ObakeNanaConfig{});
    const ObakeNanaDecision decision = choose_move(position, state, ObakeNanaConfig{});
    expect(is_legal(position, decision.move), "check evasion move is legal");
    expect(decision.move.from.has_value() && *decision.move.from == sq(5, 9), "check is evaded by the king");
    expect(decision.reason != MoveReason::NoLegalMoves, "check position still has evasions");
}

void test_rejects_bad_input() {
    bool threw = false;
    try {
        (void)build_episode_state(std::span<const Position>{}, ObakeNanaConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "empty history must throw");

    const Position start = Position::startpos();
    const EpisodeState state = build_episode_state(std::vector<Position>{start}, ObakeNanaConfig{});
    const Position after_black = start.after_move(move_from(sq(7, 7), sq(7, 6)));
    threw = false;
    try {
        (void)choose_move(after_black, state, ObakeNanaConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "owner mismatch must throw");

    const std::vector<Position> illegal{start, start};
    threw = false;
    try {
        (void)build_episode_state(illegal, ObakeNanaConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "non-legal transition must throw");
}

/*
{
  "責務": { "test_repetition_keeps_legal_candidates": "千日手が成立した履歴でも、探索が Core の合法手だけから 1 手を返し、候補から外さないことを確かめる（Issue #467）" },
  "処理": [
    "玉だけの局面で 5i-5h、5a-5b、5h-5i、5b-5a を 3 回繰り返し、初期局面が 4 回目に現れる履歴を作る",
    "Core の千日手判定が Draw になることで履歴の作りを確かめる",
    "履歴つきの探索が合法手を返し、その手が合法手の一覧に含まれることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "不一致なら failures を増やす"
}
*/
void test_repetition_keeps_legal_candidates() {
    const Position start = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
    const Move cycle[4] = {
        move_from(sq(5, 9), sq(5, 8)),
        move_from(sq(5, 1), sq(5, 2)),
        move_from(sq(5, 8), sq(5, 9)),
        move_from(sq(5, 2), sq(5, 1)),
    };
    std::vector<Position> history{start};
    for (int round = 0; round < 3; ++round) {
        for (const Move& move : cycle) {
            history.push_back(history.back().after_move(move));
        }
    }
    expect(adjudicate_repetition(history).status == RepetitionStatus::Draw,
           "fourth occurrence of the start position is a repetition draw");

    ObakeNanaConfig config;
    config.seed = 3;
    ObakeNanaEngine engine(config);
    const SearchRequest request{history.back(), SearchLimits{}, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(request);
    expect(is_legal(history.back(), result.best_move), "repetition history still yields a legal move");
}

} // namespace

/*
{
  "責務": { "test_game_reset": "同じ Engine で次の対局の履歴を渡したとき、前の対局の昼夜と駒追跡が持ち越されないことを確かめる" },
  "処理": [
    "period 1 の Engine で 2 手進んだ局面（昼）を探索する",
    "続けて startpos だけの新しい対局を探索し、夜・0 手目・ID 20 からの追跡になることを確かめる"
  ]
}
*/
void test_game_reset() {
    const Position start = Position::startpos();
    const Position after_silver = start.after_move(move_from(sq(7, 9), sq(6, 8)));
    const Position after_reply = after_silver.after_move(move_from(sq(3, 3), sq(3, 4)));
    const std::vector<Position> long_history{start, after_silver, after_reply};
    ObakeNanaConfig config;
    config.period = 1;
    ObakeNanaEngine engine(config);
    const SearchRequest first{after_reply, SearchLimits{}, SearchHistoryView{std::span<const Position>(long_history)}};
    (void)engine.search(first);
    expect(engine.last_decision().record.phase == Phase::Day, "first game is day at own turn 1");

    const std::vector<Position> new_history{start};
    const SearchRequest second{start, SearchLimits{}, SearchHistoryView{std::span<const Position>(new_history)}};
    (void)engine.search(second);
    const ObakeNanaDecision& decision = engine.last_decision();
    expect(decision.record.phase == Phase::Night, "new game starts at night");
    expect(decision.record.own_turn == 0, "new game starts at own turn 0");
    const EpisodeState state = build_episode_state(new_history, config);
    expect(state.next_id == 20, "new game ids restart after the 19 initial pieces");
}

int main() {
    test_repetition_keeps_legal_candidates();
    test_game_reset();
    test_phase_cycle();
    test_start_state();
    test_night_excursion();
    test_day_return();
    test_cannot_return();
    test_white_direction();
    test_capture_ends_tracking();
    test_drop_creates_new_id();
    test_promotion_updates_type();
    test_reproducible_self_play();
    test_home_blocked_uses_neighbour();
    test_win_opportunity_preferred();
    test_no_legal_moves_is_terminal();
    test_check_evasion_is_legal();
    test_tie_break_varies_with_seed();
    test_rejects_bad_input();
    if (failures != 0) {
        std::fprintf(stderr, "obake_nana_test: %d failure(s)\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("obake_nana_test: all checks passed\n");
    return EXIT_SUCCESS;
}
