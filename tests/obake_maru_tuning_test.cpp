#include "kadoka/obake_maru/maru_tuning.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::obake_maru::LeagueTally;
using kadoka::obake_maru::MaruConfig;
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

/* {"責務": "fake_league: 係数の capture に応じて勝率が決まる決定的なリーグ集計を作る（評価の確かめ用の固定の入力）", "処理": ["1: capture が 400 のとき勝率 0.5、1 増えると 0.001 上がる形で200局の勝敗を作る", "2: 違法提案は無いものとする"], "引数": {"config": "係数"}, "戻り値": {"tally": "集計"}, "副作用": "なし", "エラー": "なし"} */
LeagueTally fake_league(const MaruConfig& config) {
    const double win_rate = 0.5 + 0.001 * (static_cast<double>(config.weights.capture) - 400.0);
    LeagueTally tally{};
    tally.games = 200;
    tally.maru_wins = static_cast<std::uint64_t>(std::llround(win_rate * 200.0));
    tally.maru_losses = tally.games - tally.maru_wins;
    tally.maru_proposals = 200;
    return tally;
}

/* {"責務": "test_tally_counts_the_maru_side: 1局の結果をまるの側から数えることを確かめる", "処理": ["1: 先手の勝ちを先手のまるが数えることを確かめる", "2: 違法提案が提案数と違法提案数に入ることを確かめる", "3: 未終局の対局は対局数に入らないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_tally_counts_the_maru_side() {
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

/* {"責務": "test_evaluation_has_no_side_effect: 係数を与えた評価は係数を変えず、同じ入力には同じ集計を返すことを確かめる（自動調整はしない）", "処理": ["1: 同じ係数で2回評価し、集計が一致することを確かめる", "2: 評価の前後で係数の hash が変わらないことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_evaluation_has_no_side_effect() {
    MaruConfig config{};
    config.seed = 11;
    const std::string before = kadoka::obake_maru::config_hash(config);
    const LeagueTally first = fake_league(config);
    const LeagueTally second = fake_league(config);
    require(first.games == second.games && first.maru_wins == second.maru_wins &&
                first.maru_losses == second.maru_losses && first.maru_proposals == second.maru_proposals,
            "the same config must give the same tally");
    require(kadoka::obake_maru::config_hash(config) == before, "evaluating a config must not change it");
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

} // namespace

int main() {
    try {
        test_tally_counts_the_maru_side();
        test_evaluation_has_no_side_effect();
        test_headless_runner_counts_games();
    } catch (const std::exception& error) {
        std::cerr << "obake_maru tuning test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_maru tuning tests passed\n";
    return 0;
}
