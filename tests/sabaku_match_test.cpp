#include "kadoka/sabaku/sabaku_engine.hpp"
#include "kadoka/sabaku/sabaku_league.hpp"
#include "kadoka/sabaku/sabaku_match.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using kadoka::sabaku::GameOutcome;
using kadoka::sabaku::GamePhase;
using kadoka::sabaku::LeagueCycleRequest;
using kadoka::sabaku::LeagueMatchConfig;
using kadoka::sabaku::LeagueMatchPairing;
using kadoka::sabaku::make_match_play;
using kadoka::sabaku::run_league_cycle;
using kadoka::sabaku::SabakuEngine;
using kadoka::sabaku::SabakuEngineConfig;
using kadoka::sabaku::to_candidate_outcome;
using kadoka::shogi::EngineAction;
using kadoka::shogi::Position;
using kadoka::shogi::runtime::GameEndReason;
using kadoka::shogi::runtime::GameResult;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void require(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [ResignEngine: 試験用に、探索を呼ばれると必ず投了を返すエンジンを表す],
//   補足: [手番で投了するため、投了した側の相手が勝つ結果を決定的に作れる]
// }
class ResignEngine final : public kadoka::shogi::Engine {
  public:
    using kadoka::shogi::Engine::search;

    // {
    //   責務: [name: 表示名を返す],
    //   戻り値: [name: 試験用の名前],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override {
        return "sabaku-test-resign";
    }

    // {
    //   責務: [search: 常に投了を返す],
    //   引数: [position: 局面（使わない）] [limits: 制限（使わない）],
    //   戻り値: [result: 投了の結果],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] kadoka::shogi::SearchResult search(const Position&, const kadoka::shogi::SearchLimits&) override {
        kadoka::shogi::SearchResult result;
        result.action = EngineAction::Resign;
        result.info = "test resign";
        return result;
    }
};

// {
//   責務: [make_scored_engine: 全手を同じ評価（0）で採点する SabakuEngine を作る],
//   処理: [1: 評価が常に0の設定を作る] [2: SabakuEngine を返す],
//   引数: [seed: 同点の乱数種],
//   戻り値: [engine: 試験用の SabakuEngine],
//   副作用: [なし],
//   エラー: [なし]
// }
SabakuEngine make_scored_engine(const std::uint64_t seed) {
    SabakuEngineConfig config;
    config.score = [](const Position&, const kadoka::shogi::Move&) { return std::optional<double>(0.0); };
    config.seed = seed;
    return SabakuEngine(config);
}

// {
//   責務: [runtime_outcome: Runtime の結果と終局理由から、対局結果（GameOutcome）を作る],
//   引数: [result: 対局の結果] [reason: 終局理由],
//   戻り値: [outcome: 勝者・敗者を持たない対局結果],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::shogi::runtime::GameOutcome runtime_outcome(const GameResult result, const GameEndReason reason) {
    return kadoka::shogi::runtime::GameOutcome{result, reason, std::nullopt, std::nullopt};
}

// {
//   責務: [expect_rejected: 関数が例外を投げることを検査する],
//   引数: [action: 例外を投げるはずの処理] [message: 拒否されなかった時の失敗理由],
//   戻り値: [],
//   副作用: [action を1回呼ぶ],
//   エラー: [拒否されなければ runtime_error]
// }
template <typename Action> void expect_rejected(Action action, const char* message) {
    bool rejected = false;
    try {
        action();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, message);
}

// {
//   責務: [test_result_mapping: 先後と結果の組み合わせを候補側の勝敗へ直すことを検査する],
//   処理: [1: 先手勝ちを候補が先手・後手で検査する] [2: 後手勝ちを同様に検査する] [3: 引き分けを検査する] [4: 千日手を引き分けとして検査する] [5: 手数上限・入玉宣言は例外になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_result_mapping() {
    require(to_candidate_outcome(runtime_outcome(GameResult::BlackWin, GameEndReason::Checkmate), true) ==
                GameOutcome::CandidateWin,
            "black win must be a candidate win when the candidate is black");
    require(to_candidate_outcome(runtime_outcome(GameResult::BlackWin, GameEndReason::Checkmate), false) ==
                GameOutcome::CandidateLoss,
            "black win must be a candidate loss when the candidate is white");
    require(to_candidate_outcome(runtime_outcome(GameResult::WhiteWin, GameEndReason::Checkmate), true) ==
                GameOutcome::CandidateLoss,
            "white win must be a candidate loss when the candidate is black");
    require(to_candidate_outcome(runtime_outcome(GameResult::WhiteWin, GameEndReason::Checkmate), false) ==
                GameOutcome::CandidateWin,
            "white win must be a candidate win when the candidate is white");
    require(to_candidate_outcome(runtime_outcome(GameResult::Draw, GameEndReason::Impasse), true) == GameOutcome::Draw,
            "draw must stay a draw");

    // 千日手は引き分けとして先後のどちらでも数える（#304 暫定）
    require(to_candidate_outcome(runtime_outcome(GameResult::ReplayRequired, GameEndReason::Repetition), true) ==
                GameOutcome::Draw,
            "repetition must be a draw when the candidate is black");
    require(to_candidate_outcome(runtime_outcome(GameResult::ReplayRequired, GameEndReason::Repetition), false) ==
                GameOutcome::Draw,
            "repetition must be a draw when the candidate is white");

    expect_rejected(
        [] {
            static_cast<void>(
                to_candidate_outcome(runtime_outcome(GameResult::Unresolved, GameEndReason::PlyLimit), true));
        },
        "a game cut off by the ply limit must not be counted");
    expect_rejected(
        [] {
            static_cast<void>(
                to_candidate_outcome(runtime_outcome(GameResult::ReplayRequired, GameEndReason::Impasse), true));
        },
        "an impasse replay must not be counted");
}

// {
//   責務: [test_pairing_validation: 対局 callback の不正入力（pair が空・エンジンが空）を拒否することを検査する],
//   処理: [1: pair が空なら invalid_argument になることを確かめる] [2: エンジンが空の対局設定は invalid_argument になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_pairing_validation() {
    bool rejected = false;
    try {
        static_cast<void>(make_match_play(LeagueMatchConfig{}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a missing pairing function must be rejected");

    LeagueMatchConfig config;
    config.pair = [](GamePhase, std::size_t) { return LeagueMatchPairing{}; };
    auto play = make_match_play(config);
    rejected = false;
    try {
        static_cast<void>(play(GamePhase::GuidedSearch, 0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a pairing without engines must be rejected");
}

// {
//   責務: [test_league_cycle_through_runtime: Runtime の対局を play callback にしてリーグ1サイクルを行い、候補の投了が負けとして集計されることを検査する],
//   処理: [1: 候補を投了するエンジン、相手を SabakuEngine にする] [2: 探索局は候補を先手、自己対局は候補を後手にする]
//         [3: 4局のリーグ1サイクルを行う] [4: 全局が候補の負けとして集計されることを確かめる] [5: 採用されず値が保たれることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_league_cycle_through_runtime() {
    ResignEngine candidate;
    SabakuEngine opponent = make_scored_engine(7);

    LeagueMatchConfig config;
    config.pair = [&candidate, &opponent](GamePhase phase, std::size_t) {
        LeagueMatchPairing pairing;
        pairing.candidate_is_black = phase == GamePhase::GuidedSearch;
        pairing.black = pairing.candidate_is_black ? static_cast<kadoka::shogi::Engine*>(&candidate)
                                                   : static_cast<kadoka::shogi::Engine*>(&opponent);
        pairing.white = pairing.candidate_is_black ? static_cast<kadoka::shogi::Engine*>(&opponent)
                                                   : static_cast<kadoka::shogi::Engine*>(&candidate);
        return pairing;
    };

    LeagueCycleRequest request;
    request.games = 4;
    request.play = make_match_play(config);
    request.parameter.name = "test_parameter";
    request.parameter.value = 0.5;
    request.parameter.min_value = 0.0;
    request.parameter.max_value = 1.0;
    request.parameter.step = 0.1;
    request.policy.min_games = 4;
    request.policy.adopt_margin = 0.02;

    const auto result = run_league_cycle(request);
    require(result.total.losses == 4 && result.total.wins == 0 && result.total.draws == 0,
            "every game where the candidate resigns must count as a candidate loss");
    require(result.guided_search.losses == 2 && result.self_play.losses == 2,
            "both phases must be recorded through the runtime callback");
    require(result.update.decision == kadoka::sabaku::TuningDecision::Hold, "a losing league must hold the value");
    require(result.update.parameter.value == 0.5, "a held value must not move");
}

// {
//   責務: [test_unresolved_match_is_rejected: 手数上限で決着しない対局を例外にし、勝敗に数えないことを検査する],
//   処理: [1: 手数上限を1に設定し、両者が指す対局を行う] [2: 決着しないため例外になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_unresolved_match_is_rejected() {
    SabakuEngine black = make_scored_engine(1);
    SabakuEngine white = make_scored_engine(2);

    LeagueMatchConfig config;
    config.limits.max_plies = 1;
    config.pair = [&black, &white](GamePhase, std::size_t) {
        LeagueMatchPairing pairing;
        pairing.black = &black;
        pairing.white = &white;
        pairing.candidate_is_black = true;
        return pairing;
    };
    auto play = make_match_play(config);
    bool rejected = false;
    try {
        static_cast<void>(play(GamePhase::GuidedSearch, 0));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "a game cut off by the ply limit must not be counted");
}

} // namespace

int main() {
    try {
        test_result_mapping();
        test_pairing_validation();
        test_league_cycle_through_runtime();
        test_unresolved_match_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << "sabaku match test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sabaku match test passed\n";
    return 0;
}
