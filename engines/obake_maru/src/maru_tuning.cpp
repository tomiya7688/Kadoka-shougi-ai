/* {"責務": "maru_tuning の実装。リーグ集計と、係数を与えて評価する入口を提供する。係数は自動では変えない", "依存": ["maru_tuning.hpp"]} */

#include "kadoka/obake_maru/maru_tuning.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace kadoka::obake_maru {

namespace {

/* {"責務": "MaruLeagueEngine: まるを headless 対局で使える形にする。Runtime が拒否した提案を report_rejection で再試行記録に入れる", "処理": ["1: 同じ局面で再要求されたら、直前の提案が拒否されたとみなし記録する", "2: まるに決定させ、直前の局面と提案を覚える"], "フィールド": {"maru_": "まるのエンジン", "last_position_": "直前の局面（SFEN）", "last_move_": "直前の提案手"}, "補足": "再試行の上限は MatchLimits.max_engine_attempts_per_turn（Runtime の安全上限）が担う"} */
class MaruLeagueEngine final : public shogi::Engine {
  public:
    /* {"責務": "MaruLeagueEngine: 係数を受け取って作る", "引数": {"config": "まるの係数"}, "戻り値": {}, "副作用": "なし", "エラー": "係数が範囲外なら MaruEngine と同じ例外"} */
    explicit MaruLeagueEngine(const MaruConfig& config) : maru_(config) {}

    /* {"責務": "name: まるの版付きの名前を返す", "処理": ["1: まるの name を返す"], "引数": {}, "戻り値": {"name": "版付きの名前"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::string name() const override {
        return maru_.name();
    }

    /* {"責務": "search: 同じ局面の再要求なら直前の提案を拒否済みとして記録し、まるに決定させる", "処理": ["1: 直前と同じ局面なら report_rejection を呼ぶ", "2: まるの search を呼ぶ", "3: 提案手と局面を覚える"], "引数": {"position": "観測局面", "limits": "探索の制限"}, "戻り値": {"result": "まるの探索結果"}, "副作用": "まるの再試行記録と直前の記録を変える", "エラー": "なし"} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        std::string sfen = position.to_sfen();
        if (last_position_ && *last_position_ == sfen && last_move_) {
            maru_.report_rejection(position, *last_move_);
        }
        shogi::SearchResult result = maru_.search(position, limits);
        last_position_ = std::move(sfen);
        last_move_.reset();
        if (result.action == shogi::EngineAction::Move) {
            last_move_ = result.best_move;
        }
        return result;
    }

  private:
    MaruEngine maru_;
    std::optional<std::string> last_position_{};
    std::optional<Move> last_move_{};
};

} // namespace

/* {"責務": "LeagueTally::add の実装: 各欄を足す", "処理": ["1: 欄ごとに加算する"], "引数": {"other": "足す集計"}, "戻り値": {}, "副作用": "この集計を変更する", "エラー": "なし"} */
void LeagueTally::add(const LeagueTally& other) noexcept {
    games += other.games;
    maru_wins += other.maru_wins;
    maru_losses += other.maru_losses;
    draws += other.draws;
    maru_proposals += other.maru_proposals;
    maru_illegal += other.maru_illegal;
}

/* {"責務": "tally_match の実装: 1局をまるの側から数える", "処理": ["1: 終局の勝敗と引き分けを数える", "2: 受理された手を手番の交代で、まるの手だけ数える", "3: 違法出力数を加える"], "引数": {"result": "対局結果", "maru_color": "まるの色", "first_mover": "開始の手番"}, "戻り値": {"tally": "まるの集計"}, "副作用": "なし", "エラー": "なし"} */
LeagueTally tally_match(const shogi::runtime::MatchResult& result, Color maru_color, Color first_mover) {
    LeagueTally tally{};
    const shogi::runtime::GameResult outcome = result.outcome.result;
    if (outcome == shogi::runtime::GameResult::Draw) {
        tally.games = 1;
        tally.draws = 1;
    } else if (outcome == shogi::runtime::GameResult::BlackWin || outcome == shogi::runtime::GameResult::WhiteWin) {
        tally.games = 1;
        if (result.outcome.winner.has_value()) {
            if (*result.outcome.winner == maru_color) {
                tally.maru_wins = 1;
            } else {
                tally.maru_losses = 1;
            }
        }
    }

    std::uint64_t accepted_by_maru = 0;
    for (std::size_t index = 0; index < result.accepted_moves.size(); ++index) {
        const Color mover = index % 2 == 0 ? first_mover : shogi::opposite(first_mover);
        accepted_by_maru += mover == maru_color ? 1 : 0;
    }
    const std::uint32_t illegal =
        maru_color == Color::Black ? result.black_illegal_outputs : result.white_illegal_outputs;
    tally.maru_illegal = illegal;
    tally.maru_proposals = accepted_by_maru + illegal;
    return tally;
}

/* {"責務": "make_headless_league_runner の実装: 手番を交互にした headless 対局の集計を返す関数を作る。係数は変えない", "処理": ["1: 係数を受け取ると、games 局を行う", "2: まるの色を交互にし、相手と対局する", "3: 局ごとの集計を足す"], "引数": {"opponent": "相手", "initial_position": "開始局面", "games": "対局数", "limits": "制限"}, "戻り値": {"runner": "係数を受け取る関数"}, "副作用": "返された関数の呼び出しで対局する", "エラー": "なし"} */
LeagueRunner make_headless_league_runner(shogi::Engine& opponent, const shogi::Position& initial_position,
                                         std::uint64_t games, const shogi::runtime::MatchLimits& limits) {
    const Color first_mover = initial_position.side_to_move();
    return [&opponent, initial_position, games, limits, first_mover](const MaruConfig& config) {
        LeagueTally total{};
        for (std::uint64_t game = 0; game < games; ++game) {
            const Color maru_color = game % 2 == 0 ? Color::Black : Color::White;
            MaruLeagueEngine maru(config);
            const shogi::runtime::MatchResult result =
                maru_color == Color::Black
                    ? shogi::runtime::run_headless_match(maru, opponent, initial_position, limits)
                    : shogi::runtime::run_headless_match(opponent, maru, initial_position, limits);
            total.add(tally_match(result, maru_color, first_mover));
        }
        return total;
    };
}

} // namespace kadoka::obake_maru
