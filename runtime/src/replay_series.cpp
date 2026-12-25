#include "kadoka/runtime/replay_series.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::runtime {
namespace {

using Milliseconds = std::chrono::milliseconds;
using Clocks = std::array<std::optional<PlayerTimeControl>, 2>;

// 参加者を配列の添字に変換する
std::size_t index_of(SeriesParticipant participant) noexcept {
    return participant == SeriesParticipant::PlayerA ? 0 : 1;
}

SeriesParticipant opposite_participant(SeriesParticipant participant) noexcept {
    return participant == SeriesParticipant::PlayerA
        ? SeriesParticipant::PlayerB
        : SeriesParticipant::PlayerA;
}

// 盤の番号で先手を決める。盤 0 は Player A が先手、盤 1 は Player B が先手（先後入れ替え）
SeriesParticipant black_participant_for_board(std::uint32_t board_index) noexcept {
    return board_index % 2 == 0 ? SeriesParticipant::PlayerA : SeriesParticipant::PlayerB;
}

// 参加者に対応するエンジンを返す
Engine& engine_for(SeriesParticipant participant, Engine& player_a, Engine& player_b) noexcept {
    return participant == SeriesParticipant::PlayerA ? player_a : player_b;
}

const SeriesParticipantSettings& settings_for(
    SeriesParticipant participant,
    const ReplaySeriesLimits& limits) noexcept {
    return participant == SeriesParticipant::PlayerA ? limits.player_a : limits.player_b;
}

// 盤の中で指定の色を持った参加者を返す
SeriesParticipant participant_for_color(const ReplayBoardRecord& board, Color color) noexcept {
    return color == Color::Black ? board.black_participant : board.white_participant;
}

/*
{
  "責務": "1盤分の MatchLimits を作る。探索条件と時計は盤の色ではなく参加者に従う",
  "処理": [
    "board_rules を基に MatchLimits を複製する",
    "先手・後手の探索条件を、その盤で各色を持つ参加者の設定にする",
    "先手・後手の時計を、現在の参加者別の時計にする"
  ],
  "引数": {
    "limits": "Series の実行条件",
    "black": "この盤で先手を持つ参加者",
    "white": "この盤で後手を持つ参加者",
    "clocks": "参加者別の現在の時計（添字は index_of）"
  },
  "戻り値": {
    "board_limits": "Headless Match Runtime に渡す1盤分の条件"
  }
}
*/
MatchLimits make_board_limits(
    const ReplaySeriesLimits& limits,
    SeriesParticipant black,
    SeriesParticipant white,
    const Clocks& clocks) {
    MatchLimits board_limits = limits.board_rules;

    board_limits.black_search = settings_for(black, limits).search;
    board_limits.black_time_control = clocks[index_of(black)];

    board_limits.white_search = settings_for(white, limits).search;
    board_limits.white_time_control = clocks[index_of(white)];

    return board_limits;
}

/*
{
  "責務": "終わった盤の残り持ち時間を、同じ参加者の次の盤の持ち時間に引き継ぐ",
  "処理": [
    "先手の残り持ち時間を、先手を持っていた参加者の時計に書き込む",
    "後手の残り持ち時間を、後手を持っていた参加者の時計に書き込む",
    "時計の無い参加者、または残り時間の無い色は変更しない"
  ],
  "引数": {
    "clock": "終わった盤の時計の記録",
    "black": "その盤で先手を持っていた参加者",
    "white": "その盤で後手を持っていた参加者",
    "clocks": "参加者別の現在の時計。書き換えられる"
  },
  "副作用": {
    "clocks": "参加者の main_time を残り持ち時間に置き換える。秒読み（byoyomi）は変更しない"
  }
}
*/
void carry_remaining_main_time(
    const MatchClockSnapshot& clock,
    SeriesParticipant black,
    SeriesParticipant white,
    Clocks& clocks) {
    const auto carry = [&clocks](SeriesParticipant participant, std::optional<Milliseconds> remaining) {
        std::optional<PlayerTimeControl>& control = clocks[index_of(participant)];
        // 時計が無い、または残り時間が記録されていない場合は設定を保つ
        if (control.has_value() && remaining.has_value()) {
            control->main_time = *remaining;
        }
    };

    carry(black, clock.black_main_remaining);
    carry(white, clock.white_main_remaining);
}

} // namespace

ReplaySeriesResult run_replay_series(
    Engine& player_a_engine,
    Engine& player_b_engine,
    const Position& initial_position,
    const ReplaySeriesLimits& limits) {
    ReplaySeriesResult series;

    // 参加者別の現在の時計。CarryRemainingMain のときだけ盤の間に残り時間で更新される
    Clocks clocks{limits.player_a.time_control, limits.player_b.time_control};

    for (std::uint32_t board_index = 0;; ++board_index) {
        // 指し直し盤は必ず標準初期局面から始める。最初の盤だけ呼び出し元の局面を使う
        const Position start = board_index == 0 ? initial_position : Position::startpos();

        const SeriesParticipant black = black_participant_for_board(board_index);
        const SeriesParticipant white = opposite_participant(black);
        const MatchLimits board_limits = make_board_limits(limits, black, white, clocks);

        series.boards.push_back(ReplayBoardRecord{
            board_index,
            black,
            white,
            run_headless_match(
                engine_for(black, player_a_engine, player_b_engine),
                engine_for(white, player_a_engine, player_b_engine),
                start,
                board_limits),
        });
        const ReplayBoardRecord& board = series.boards.back();

        switch (board.match.outcome.result) {
        case GameResult::BlackWin:
        case GameResult::WhiteWin: {
            // 勝ちの盤には make_win_outcome により勝者の色が必ず入る
            if (!board.match.outcome.winner.has_value()) {
                throw std::logic_error("勝ちの盤に勝者の色がありません");
            }
            const SeriesParticipant winner = participant_for_color(board, *board.match.outcome.winner);
            series.status = ReplaySeriesStatus::Decided;
            series.winner = winner;
            series.loser = opposite_participant(winner);
            return series;
        }
        case GameResult::Draw:
            // 真の引き分けは勝者を作らずに止める
            series.status = ReplaySeriesStatus::Draw;
            return series;
        case GameResult::Unresolved:
            // 盤が未確定なら勝者を作らずに止める
            series.status = ReplaySeriesStatus::UnresolvedBoard;
            return series;
        case GameResult::ReplayRequired:
            // 最初の盤を除く指し直し回数が上限に達していれば、勝者を作らずに止める
            if (board_index >= limits.max_replays) {
                series.status = ReplaySeriesStatus::ReplayLimit;
                return series;
            }
            // 次の盤へ進む。ResetConfigured のときは時計を変更しない
            if (limits.clock_policy == ReplayClockPolicy::CarryRemainingMain) {
                carry_remaining_main_time(board.match.clock, black, white, clocks);
            }
            break;
        }
    }
}

} // namespace kadoka::shogi::runtime
