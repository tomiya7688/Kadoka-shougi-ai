#include "kadoka/obake_maru/maru_tuning.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::obake_maru::LeagueTally;
using kadoka::obake_maru::MaruConfig;
using kadoka::obake_maru::TuningObjectiveSpec;
using kadoka::shogi::Color;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchResult;

// 平手の初期局面（先手番）。
const char kStartSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

/* {"責務": "require: Releaseでも検査を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {"責務": "ResignEngine: 手番で必ず投了するテスト用の相手", "処理": ["1: 投了の結果を返す"], "フィールド": {}, "補足": "まるが先手でも後手でも、相手の手番で終局させる"} */
class ResignEngine final : public kadoka::shogi::Engine {
  public:
    /* {"責務": "name: テスト用の名前を返す", "処理": ["1: 固定の名前を返す"], "引数": {}, "戻り値": {"name": "名前"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::string name() const override {
        return "resign-test";
    }

    /* {"責務": "search: 必ず投了を返す", "処理": ["1: action を Resign にする"], "引数": {"position": "局面", "limits": "制限"}, "戻り値": {"result": "投了"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] SearchResult search(const Position&, const SearchLimits&) override {
        SearchResult result{};
        result.action = kadoka::shogi::EngineAction::Resign;
        return result;
    }
};

/* {"責務": "fake_league: 係数の capture が 400 の時に勝率 0.5、1 増えると 0.001 下がる決定的なリーグを作る", "処理": ["1: 勝率から200局の勝敗を作る", "2: 違法提案は無いものとする"], "引数": {"config": "係数"}, "戻り値": {"tally": "集計"}, "副作用": "なし", "エラー": "なし"} */
LeagueTally fake_league(const MaruConfig& config) {
    const double win_rate = 0.5 + 0.001 * (static_cast<double>(config.weights.capture) - 400.0);
    LeagueTally tally{};
    tally.games = 200;
    tally.maru_wins = static_cast<std::uint64_t>(std::llround(win_rate * 200.0));
    tally.maru_losses = tally.games - tally.maru_wins;
    tally.maru_proposals = 200;
    return tally;
}

/* {"責務": "test_objective_and_tally: 目的値の判定条件と、局の集計を確かめる", "処理": ["1: 対局数が足りなければ目的値は空", "2: 目標勝率と一致すれば 0、違法提案率の超過は減点", "3: 1局の結果をまるの側から数える"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_objective_and_tally() {
    const TuningObjectiveSpec spec{};
    LeagueTally few{};
    few.games = 199;
    few.maru_wins = 60;
    require(!kadoka::obake_maru::objective_score(few, spec).has_value(), "too few games must not be judged");

    LeagueTally on_target{};
    on_target.games = 200;
    on_target.maru_wins = 60;
    on_target.maru_losses = 140;
    const auto zero = kadoka::obake_maru::objective_score(on_target, spec);
    require(zero.has_value() && std::abs(*zero) < 1e-9, "a win rate on target must score zero");

    LeagueTally illegal = on_target;
    illegal.maru_proposals = 100;
    illegal.maru_illegal = 30;
    const auto penalized = kadoka::obake_maru::objective_score(illegal, spec);
    require(penalized.has_value() && std::abs(*penalized + 0.1) < 1e-9,
            "an illegal rate of 0.3 over the 0.2 limit must cost 0.1");

    const kadoka::shogi::runtime::MatchResult match{};
    kadoka::shogi::runtime::MatchResult won = match;
    won.outcome =
        kadoka::shogi::runtime::make_win_outcome(Color::Black, kadoka::shogi::runtime::GameEndReason::Checkmate);
    won.accepted_moves.resize(3);
    won.black_illegal_outputs = 2;
    const auto tally = kadoka::obake_maru::tally_match(won, Color::Black, Color::Black);
    require(tally.games == 1 && tally.maru_wins == 1 && tally.maru_losses == 0, "a black win must count for black");
    require(tally.maru_proposals == 4 && tally.maru_illegal == 2,
            "black proposals are the accepted moves of black (2) plus its illegal outputs (2)");

    kadoka::shogi::runtime::MatchResult unfinished = match;
    unfinished.outcome.result = kadoka::shogi::runtime::GameResult::Unresolved;
    const auto not_counted = kadoka::obake_maru::tally_match(unfinished, Color::White, Color::Black);
    require(not_counted.games == 0, "an unresolved game must not count as a game");
}

/* {"責務": "test_league_loop_improves_and_is_reproducible: リーグ反復で係数が目標へ近づき、同じ入力なら同じ結果になることを確かめる", "処理": ["1: 開始の目的値を測る", "2: 30世代の反復を2回行う", "3: 最後の目的値が開始より高く、2回の結果が一致することを確かめる", "4: 採用した世代が1つ以上あることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_league_loop_improves_and_is_reproducible() {
    MaruConfig start{};
    start.seed = 11;
    const TuningObjectiveSpec spec{};
    const auto first = kadoka::obake_maru::tune_maru(start, 30, spec, fake_league);
    const auto second = kadoka::obake_maru::tune_maru(start, 30, spec, fake_league);

    const auto start_score = kadoka::obake_maru::objective_score(fake_league(start), spec);
    const auto final_score = kadoka::obake_maru::objective_score(fake_league(first.final_config), spec);
    require(start_score.has_value() && final_score.has_value(), "both scores must be judged");
    require(*final_score > *start_score, "the league loop must improve the objective");
    require(kadoka::obake_maru::config_hash(first.final_config) == kadoka::obake_maru::config_hash(second.final_config),
            "the same league inputs must give the same final config");
    require(first.history.size() == 30, "every generation must be recorded");

    bool any_adopted = false;
    for (const auto& row : first.history) {
        any_adopted = any_adopted || row.candidate_adopted;
    }
    require(any_adopted, "at least one candidate must be adopted");
}

/* {"責務": "test_no_data_keeps_start: 対局の結果が判定できない時は係数を変えないことを確かめる", "処理": ["1: 集計が空のリーグで反復する", "2: 最後の係数が開始と同じで、採用された世代が無いことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_no_data_keeps_start() {
    MaruConfig start{};
    start.seed = 5;
    const auto report =
        kadoka::obake_maru::tune_maru(start, 5, TuningObjectiveSpec{}, [](const MaruConfig&) { return LeagueTally{}; });
    require(kadoka::obake_maru::config_hash(report.final_config) == kadoka::obake_maru::config_hash(start),
            "without league data the config must stay the start");
    for (const auto& row : report.history) {
        require(!row.candidate_adopted, "without league data no candidate may be adopted");
    }
}

/* {"責務": "test_headless_runner_counts_games: headless 対局の集計関数が局数と色の交代を数えることを確かめる", "処理": ["1: 即投了の相手と2局を行う", "2: 2局とも対局が数えられ、まるが両方勝つことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_headless_runner_counts_games() {
    ResignEngine opponent;
    const Position initial = Position::from_sfen(kStartSfen);
    const auto runner =
        kadoka::obake_maru::make_headless_league_runner(opponent, initial, 2, kadoka::shogi::runtime::MatchLimits{});
    MaruConfig config{};
    config.seed = 1;
    config.distraction_enabled = false;
    const LeagueTally tally = runner(config);
    require(tally.games == 2, "two games must be counted");
    require(tally.maru_wins == 2, "the resigning opponent must lose both games");
}

/* {"責務": "test_invalid_spec_is_rejected: 目的値の設計値が範囲外なら拒否することを確かめる", "処理": ["1: 最小対局数0を渡して、invalid_argument を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "拒否されなければ runtime_error"} */
void test_invalid_spec_is_rejected() {
    TuningObjectiveSpec spec{};
    spec.min_games = 0;
    bool rejected = false;
    try {
        (void)kadoka::obake_maru::tune_maru(MaruConfig{}, 1, spec, fake_league);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "min_games of zero must be rejected");
}

} // namespace

int main() {
    try {
        test_objective_and_tally();
        test_league_loop_improves_and_is_reproducible();
        test_no_data_keeps_start();
        test_headless_runner_counts_games();
        test_invalid_spec_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << "obake_maru tuning test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_maru tuning tests passed\n";
    return 0;
}
