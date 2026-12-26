#undef NDEBUG
#include "kadoka/runtime/replay_series.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

using std::chrono::milliseconds;

/*
{
  "責務": "局面の手番と ply に応じて決まった手を返すテスト用エンジン。投了する呼び出し番号も指定できる",
  "フィールド": {
    "calls_": "search が呼ばれた回数（1 始まり）",
    "last_node_limit_": "最後に受け取った node_limit",
    "time_limits_": "search ごとに受け取った time_limit の列（1 回目が先頭）",
    "resign_on_call_": "この番号の呼び出しで投了する。0 は投了しない"
  },
  "補足": "王を 5i-5h（先手）と 5a-5b（後手）の間で往復させる。王の位置で手を決めるため、標準初期局面からの往復は 12 ply で4回同一局面になる"
}
*/
class ScriptedEngine final : public Engine {
  public:
    explicit ScriptedEngine(unsigned resign_on_call = 0, bool sleep_on_first_call = false)
        : resign_on_call_(resign_on_call), sleep_on_first_call_(sleep_on_first_call) {}

    [[nodiscard]] std::string name() const override {
        return "replay-series-test-engine";
    }

    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        ++calls_;
        last_node_limit_ = limits.node_limit;
        time_limits_.push_back(limits.time_limit);

        // 時計の計測に差を作るため、最初の呼び出しだけ短く待つ
        if (sleep_on_first_call_ && calls_ == 1) {
            std::this_thread::sleep_for(milliseconds(50));
        }

        SearchResult result;
        if (resign_on_call_ != 0 && calls_ == resign_on_call_) {
            result.action = EngineAction::Resign;
            return result;
        }
        result.best_move = scripted_move(position);
        return result;
    }

    [[nodiscard]] unsigned calls() const noexcept {
        return calls_;
    }

    [[nodiscard]] std::optional<std::uint64_t> last_node_limit() const noexcept {
        return last_node_limit_;
    }

    /*
    {
      "責務": "指定した番号の search 呼び出しで受け取った time_limit を返す",
      "処理": [
        "番号が 1 始まりの呼び出し回数に対応する要素を返す",
        "その番号の呼び出しが無い場合は空を返す"
      ],
      "引数": {
        "call_number": "1 始まりの search 呼び出し番号"
      },
      "戻り値": {
        "time_limit": "その呼び出しで受け取った time_limit。呼び出しが無い、または時計が無い場合は空"
      }
    }
    */
    [[nodiscard]] std::optional<std::chrono::milliseconds> time_limit_of_call(unsigned call_number) const {
        if (call_number == 0 || call_number > time_limits_.size()) {
            return std::nullopt;
        }
        return time_limits_[call_number - 1];
    }

  private:
    // 王の現在位置で往復手を決める。ply は局面により始まりが違うため使わない
    [[nodiscard]] static Move scripted_move(const Position& position) {
        const Piece& black_square = position.at(Square{5, 9});
        const bool black_king_home =
            black_square.type == PieceType::King && black_square.color == Color::Black;
        if (position.side_to_move() == Color::Black) {
            return black_king_home
                ? Move{Square{5, 9}, Square{5, 8}, PieceType::None, false}
                : Move{Square{5, 8}, Square{5, 9}, PieceType::None, false};
        }
        const Piece& white_square = position.at(Square{5, 1});
        const bool white_king_home =
            white_square.type == PieceType::King && white_square.color == Color::White;
        return white_king_home
            ? Move{Square{5, 1}, Square{5, 2}, PieceType::None, false}
            : Move{Square{5, 2}, Square{5, 1}, PieceType::None, false};
    }

    unsigned calls_{0};
    std::optional<std::uint64_t> last_node_limit_{};
    std::vector<std::optional<std::chrono::milliseconds>> time_limits_{};
    unsigned resign_on_call_{0};
    bool sleep_on_first_call_{false};
};

// 王だけの局面。ply 500 の先手番で 1 手指すと持将棋（指し直し）になる
Position impasse_position() {
    return Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 500");
}

ReplaySeriesLimits default_limits() {
    ReplaySeriesLimits limits;
    limits.board_rules.max_plies = 64;
    return limits;
}

} // namespace

int main() {
    {
        // 盤 0 は持将棋で指し直し。盤 1 は Player B が先手で最初に投了し、Player A が勝つ
        ScriptedEngine player_a;
        ScriptedEngine player_b{1};
        ReplaySeriesLimits limits = default_limits();
        limits.board_rules.max_plies = 16;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, impasse_position(), limits);

        assert(series.status == ReplaySeriesStatus::Decided);
        assert(series.winner == SeriesParticipant::PlayerA);
        assert(series.loser == SeriesParticipant::PlayerB);
        assert(series.boards.size() == 2);

        const ReplayBoardRecord& first = series.boards[0];
        assert(first.board_index == 0);
        assert(first.black_participant == SeriesParticipant::PlayerA);
        assert(first.white_participant == SeriesParticipant::PlayerB);
        assert(first.match.outcome.result == GameResult::ReplayRequired);
        assert(first.match.outcome.reason == GameEndReason::Impasse);
        assert(first.match.final_position.ply() == 501);

        // 指し直し盤は標準初期局面から始まり、先後が入れ替わる
        const ReplayBoardRecord& second = series.boards[1];
        assert(second.board_index == 1);
        assert(second.black_participant == SeriesParticipant::PlayerB);
        assert(second.white_participant == SeriesParticipant::PlayerA);
        assert(second.match.outcome.result == GameResult::WhiteWin);
        assert(second.match.outcome.reason == GameEndReason::Resignation);
        // 標準初期局面の ply は 1（Position の既定値）
        assert(second.match.final_position.ply() == Position::startpos().ply());

        assert(player_a.calls() == 1);
        assert(player_b.calls() == 1);
    }

    {
        // 千日手が2回続いた後、盤 2 で Player A（先手）が投了する。勝者は Player B
        const Position initial = Position::startpos();
        ScriptedEngine player_a{13};
        ScriptedEngine player_b;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, initial, default_limits());

        assert(series.status == ReplaySeriesStatus::Decided);
        assert(series.winner == SeriesParticipant::PlayerB);
        assert(series.loser == SeriesParticipant::PlayerA);
        assert(series.boards.size() == 3);

        for (std::size_t i = 0; i < 2; ++i) {
            assert(series.boards[i].match.outcome.result == GameResult::ReplayRequired);
            assert(series.boards[i].match.outcome.reason == GameEndReason::Repetition);
            assert(series.boards[i].match.accepted_moves.size() == 12);
        }

        // 色は盤ごとに A, B, A と入れ替わる
        assert(series.boards[0].black_participant == SeriesParticipant::PlayerA);
        assert(series.boards[1].black_participant == SeriesParticipant::PlayerB);
        assert(series.boards[2].black_participant == SeriesParticipant::PlayerA);
        assert(series.boards[2].match.outcome.result == GameResult::WhiteWin);
        assert(series.boards[2].match.outcome.reason == GameEndReason::Resignation);

        assert(player_a.calls() == 13);
        assert(player_b.calls() == 12);
    }

    {
        // max_replays = 0 では最初の盤の指し直しを開始せず、勝者を作らずに止まる
        ScriptedEngine player_a;
        ScriptedEngine player_b;
        ReplaySeriesLimits limits = default_limits();
        limits.board_rules.max_plies = 16;
        limits.max_replays = 0;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, impasse_position(), limits);

        assert(series.status == ReplaySeriesStatus::ReplayLimit);
        assert(!series.winner.has_value());
        assert(!series.loser.has_value());
        assert(series.boards.size() == 1);
        assert(series.boards[0].match.outcome.result == GameResult::ReplayRequired);
        assert(player_b.calls() == 0);
    }

    {
        // max_replays = 1 で指し直しが再び千日手になると、2 盤目で上限に達して止まる
        const Position initial = Position::startpos();
        ScriptedEngine player_a;
        ScriptedEngine player_b;
        ReplaySeriesLimits limits = default_limits();
        limits.max_replays = 1;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, initial, limits);

        assert(series.status == ReplaySeriesStatus::ReplayLimit);
        assert(!series.winner.has_value());
        assert(!series.loser.has_value());
        assert(series.boards.size() == 2);
        assert(series.boards[1].match.outcome.result == GameResult::ReplayRequired);
        assert(series.boards[1].black_participant == SeriesParticipant::PlayerB);
    }

    {
        // 盤の手数上限で未確定になった場合は勝者を作らずに止まる
        const Position initial = Position::startpos();
        ScriptedEngine player_a;
        ScriptedEngine player_b;
        ReplaySeriesLimits limits = default_limits();
        limits.board_rules.max_plies = 1;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, initial, limits);

        assert(series.status == ReplaySeriesStatus::UnresolvedBoard);
        assert(!series.winner.has_value());
        assert(series.boards.size() == 1);
        assert(series.boards[0].match.outcome.result == GameResult::Unresolved);
        assert(series.boards[0].match.outcome.reason == GameEndReason::PlyLimit);
    }

    {
        // 探索条件は色ではなく参加者に従う。持ち時間は CarryRemainingMain で残り時間を引き継ぐ
        const Position initial = Position::startpos();
        const PlayerTimeControl configured{milliseconds{600000}, milliseconds{0}};

        ScriptedEngine player_a{13, true};
        ScriptedEngine player_b;
        ReplaySeriesLimits limits = default_limits();
        limits.player_a.search.node_limit = 111;
        limits.player_b.search.node_limit = 222;
        limits.player_a.time_control = configured;
        limits.player_b.time_control = configured;
        limits.clock_policy = ReplayClockPolicy::CarryRemainingMain;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, initial, limits);

        assert(series.status == ReplaySeriesStatus::Decided);
        assert(player_a.last_node_limit() == std::optional<std::uint64_t>{111});
        assert(player_b.last_node_limit() == std::optional<std::uint64_t>{222});

        // A は盤 0 で先手、盤 1 で後手。盤 0 で使った時間の分だけ盤 1 の残りが減っている
        const auto remaining_after_first = series.boards[0].match.clock.black_main_remaining;
        const auto remaining_after_second = series.boards[1].match.clock.white_main_remaining;
        assert(remaining_after_first.has_value());
        assert(remaining_after_second.has_value());
        assert(remaining_after_first->count() < 600000);
        assert(remaining_after_second->count() <= remaining_after_first->count());
    }

    {
        // ResetConfigured では盤 1 の A の持ち時間は設定値に戻る
        const Position initial = Position::startpos();
        const PlayerTimeControl configured{milliseconds{600000}, milliseconds{0}};

        ScriptedEngine player_a{13, true};
        ScriptedEngine player_b;
        ReplaySeriesLimits limits = default_limits();
        limits.player_a.time_control = configured;
        limits.player_b.time_control = configured;
        limits.clock_policy = ReplayClockPolicy::ResetConfigured;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, initial, limits);

        assert(series.status == ReplaySeriesStatus::Decided);
        const auto remaining_after_first = series.boards[0].match.clock.black_main_remaining;
        const auto remaining_after_second = series.boards[1].match.clock.white_main_remaining;
        assert(remaining_after_first.has_value());
        assert(remaining_after_second.has_value());
        assert(remaining_after_first->count() < 600000);
        assert(remaining_after_second->count() > remaining_after_first->count());
        assert(remaining_after_second->count() >= 599900);
    }

    {
        // CarryRemainingMain では秒読みを参加者の設定値のまま保つ。盤 1 で A が最初に受け取る time_limit は、
        // 盤 0 の終了時の残り持ち時間に設定の秒読みを足した値になる（秒読みが失われると残り時間だけになる）
        const Position initial = Position::startpos();
        const PlayerTimeControl configured{milliseconds{600000}, milliseconds{30000}};

        ScriptedEngine player_a{13};
        ScriptedEngine player_b;
        ReplaySeriesLimits limits = default_limits();
        limits.player_a.time_control = configured;
        limits.player_b.time_control = configured;
        limits.clock_policy = ReplayClockPolicy::CarryRemainingMain;

        const ReplaySeriesResult series = run_replay_series(player_a, player_b, initial, limits);

        assert(series.status == ReplaySeriesStatus::Decided);
        // A は盤 0 で 6 手（呼び出し 1〜6）指し、盤 1 の 1 手目が呼び出し 7 回目になる
        const auto remaining_after_first = series.boards[0].match.clock.black_main_remaining;
        const auto time_limit_on_second = player_a.time_limit_of_call(7);
        assert(remaining_after_first.has_value());
        assert(time_limit_on_second.has_value());
        assert(time_limit_on_second->count() >= remaining_after_first->count() + 30000);
        assert(time_limit_on_second->count() <= remaining_after_first->count() + 30001);
    }

    return 0;
}
