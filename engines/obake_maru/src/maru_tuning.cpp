/* {"責務": "maru_tuning の実装。リーグ集計から目的値を作り、係数の1+1調整を行う", "依存": ["maru_tuning.hpp"]} */

#include "kadoka/obake_maru/maru_tuning.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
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

/* {"責務": "validate_spec: 目的値の設計値が有効かを確かめる", "処理": ["1: 目標勝率と違法提案率の上限が 0 以上 1 以下か確かめる", "2: 減点の係数が 0 以上で有限か確かめる", "3: 最小対局数が 1 以上か確かめる"], "引数": {"spec": "目的値の設計値"}, "戻り値": {}, "副作用": "なし", "エラー": "範囲外なら std::invalid_argument"} */
void validate_spec(const TuningObjectiveSpec& spec) {
    if (!(spec.target_win_rate >= 0.0 && spec.target_win_rate <= 1.0)) {
        throw std::invalid_argument("target_win_rate must be in [0, 1]");
    }
    if (!(spec.max_illegal_rate >= 0.0 && spec.max_illegal_rate <= 1.0)) {
        throw std::invalid_argument("max_illegal_rate must be in [0, 1]");
    }
    if (!(spec.illegal_penalty >= 0.0) || !std::isfinite(spec.illegal_penalty)) {
        throw std::invalid_argument("illegal_penalty must be finite and non-negative");
    }
    if (spec.min_games == 0) {
        throw std::invalid_argument("min_games must be at least 1");
    }
}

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

/* {"責務": "objective_score の実装: 勝率の目標からの距離と違法提案率の超過から目的値を作る", "処理": ["1: 対局数が不足なら空", "2: 勝率（引き分け0.5）と目標の差の絶対値を減点", "3: 違法提案率の超過に減点係数を掛けて減点"], "引数": {"tally": "集計", "spec": "目的値の設計値"}, "戻り値": {"score": "目的値。判定できなければ空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<double> objective_score(const LeagueTally& tally, const TuningObjectiveSpec& spec) {
    if (tally.games == 0 || tally.games < spec.min_games) {
        return std::nullopt;
    }
    const double games = static_cast<double>(tally.games);
    const double win_rate = (static_cast<double>(tally.maru_wins) + 0.5 * static_cast<double>(tally.draws)) / games;
    const double illegal_rate =
        tally.maru_proposals == 0 ? 0.0
                                  : static_cast<double>(tally.maru_illegal) / static_cast<double>(tally.maru_proposals);
    const double over = std::max(0.0, illegal_rate - spec.max_illegal_rate);
    return -std::abs(win_rate - spec.target_win_rate) - spec.illegal_penalty * over;
}

/* {"責務": "tune_maru の実装: 世代ごとに現在と候補をリーグで測り、より良い方を採用する", "処理": ["1: 設計値を検査する", "2: 世代ごとに現在の係数を測る", "3: 現在が判定できなければ採用しない", "4: propose_next の候補を測り、select_better で採用を決める"], "引数": {"start": "開始の係数", "generations": "世代数", "spec": "目的値の設計値", "run_league": "集計の関数"}, "戻り値": {"report": "結果"}, "副作用": "run_league を呼ぶ", "エラー": "設計値が範囲外なら std::invalid_argument"} */
TuningReport tune_maru(const MaruConfig& start, std::uint64_t generations, const TuningObjectiveSpec& spec,
                       const LeagueRunner& run_league) {
    validate_spec(spec);
    if (!run_league) {
        throw std::invalid_argument("run_league must be callable");
    }

    TuningReport report{};
    MaruConfig current = start;
    const double unknown = -std::numeric_limits<double>::infinity();
    for (std::uint64_t generation = 0; generation < generations; ++generation) {
        TuningGeneration row{};
        row.generation = generation;
        row.current_score = objective_score(run_league(current), spec);

        const MaruConfig candidate = propose_next(current, generation);
        row.candidate_score = objective_score(run_league(candidate), spec);

        if (row.current_score.has_value()) {
            const MaruConfig adopted =
                select_better(current, candidate, *row.current_score, row.candidate_score.value_or(unknown));
            row.candidate_adopted = config_hash(adopted) == config_hash(candidate) && row.candidate_score.has_value();
            current = adopted;
        }
        row.adopted = current;
        report.history.push_back(row);
    }
    report.final_config = current;
    return report;
}

/* {"責務": "make_headless_league_runner の実装: 手番を交互にした headless 対局の集計を返す関数を作る", "処理": ["1: 係数を受け取ると、games 局を行う", "2: まるの色を交互にし、相手と対局する", "3: 局ごとの集計を足す"], "引数": {"opponent": "相手", "initial_position": "開始局面", "games": "対局数", "limits": "制限"}, "戻り値": {"runner": "係数を受け取る関数"}, "副作用": "返された関数の呼び出しで対局する", "エラー": "なし"} */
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
