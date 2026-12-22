#include "kadoka/sabaku/sabaku_league.hpp"

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using kadoka::sabaku::GameOutcome;
using kadoka::sabaku::GamePhase;
using kadoka::sabaku::LeagueCycleRequest;
using kadoka::sabaku::phase_for_game;
using kadoka::sabaku::run_league_cycle;
using kadoka::sabaku::TuningDecision;
using kadoka::sabaku::TuningParameter;
using kadoka::sabaku::TuningPolicy;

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
//   責務: [make_parameter: 試験用の調整設定を作る],
//   処理: [1: 値 0.5、範囲 [0, 1]、幅 0.1 の設定を返す],
//   引数: [],
//   戻り値: [parameter: 試験用の設定],
//   副作用: [なし],
//   エラー: [なし]
// }
TuningParameter make_parameter() {
    TuningParameter parameter;
    parameter.name = "test_parameter";
    parameter.value = 0.5;
    parameter.min_value = 0.0;
    parameter.max_value = 1.0;
    parameter.step = 0.1;
    return parameter;
}

// {
//   責務: [test_phase_alternation: guided search と自己対局が1局ずつ交互に並ぶことを検査する],
//   処理: [1: 0局目から並べると GuidedSearch・SelfPlay が交互になることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_phase_alternation() {
    require(phase_for_game(0) == GamePhase::GuidedSearch, "game 0 must be guided search");
    require(phase_for_game(1) == GamePhase::SelfPlay, "game 1 must be self-play");
    require(phase_for_game(2) == GamePhase::GuidedSearch, "game 2 must be guided search");
    require(phase_for_game(3) == GamePhase::SelfPlay, "game 3 must be self-play");
}

// {
//   責務: [test_cycle_alternates_and_counts: 1サイクルで両種の局が交互に呼ばれ、種類別と全体の集計が一致することを検査する],
//   処理: [1: 6局の callback で呼ばれた種類の列を記録する] [2: 勝ち・負け・引き分けを種類別に集計する]
//         [3: 種類別の合計が全体と一致することを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_cycle_alternates_and_counts() {
    std::vector<GamePhase> phases;
    LeagueCycleRequest request;
    request.games = 6;
    request.parameter = make_parameter();
    request.policy = TuningPolicy{};
    request.policy.min_games = 1;
    request.play = [&phases](GamePhase phase, std::size_t index) {
        phases.push_back(phase);
        // 局番号で結果を分ける（0:勝ち 1:負け 2:引き分け を繰り返す）
        switch (index % 3) {
        case 0:
            return GameOutcome::CandidateWin;
        case 1:
            return GameOutcome::CandidateLoss;
        default:
            return GameOutcome::Draw;
        }
    };

    const auto result = run_league_cycle(request);
    require(phases.size() == 6, "every game must be played once");
    for (std::size_t index = 0; index < phases.size(); ++index) {
        require(phases[index] == phase_for_game(index), "games must alternate phases");
    }
    // 0,2,4局は guided search（index%3 = 0,2,1 の結果）、1,3,5局は self-play
    require(result.guided_search.wins + result.guided_search.losses + result.guided_search.draws == 3,
            "guided search must have three games");
    require(result.self_play.wins + result.self_play.losses + result.self_play.draws == 3,
            "self-play must have three games");
    require(result.total.wins == result.guided_search.wins + result.self_play.wins, "total wins must add up");
    require(result.total.losses == result.guided_search.losses + result.self_play.losses, "total losses must add up");
    require(result.total.draws == result.guided_search.draws + result.self_play.draws, "total draws must add up");
    require(result.update.games == 6, "update must use all six games");
}

// {
//   責務: [test_repeated_cycles_adjust: 候補が強いリーグを繰り返すと設定が範囲内で段階的に動き、劣るリーグでは動かないことを検査する],
//   処理: [1: 候補が全勝するリーグを繰り返して上限まで動くことを確かめる] [2: 候補が全敗のリーグでは現在値が保たれることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_repeated_cycles_adjust() {
    LeagueCycleRequest request;
    request.games = 4;
    request.policy.min_games = 4;
    request.policy.adopt_margin = 0.02;
    request.parameter = make_parameter();
    request.play = [](GamePhase, std::size_t) { return GameOutcome::CandidateWin; };

    // 勝ちが続けば、サイクルごとに幅 0.1 ずつ動き、上限 1.0 で止まる
    double value = request.parameter.value;
    for (int cycle = 0; cycle < 10; ++cycle) {
        request.parameter.value = value;
        const auto result = run_league_cycle(request);
        require(result.update.decision == TuningDecision::Adopt || value >= 1.0 - 1e-12,
                "a winning league must adopt until the upper bound");
        value = result.update.parameter.value;
    }
    require(value <= 1.0 + 1e-12 && value >= 1.0 - 1e-12, "value must stop at the upper bound");

    // 候補が全敗なら動かない
    request.parameter.value = 0.5;
    request.play = [](GamePhase, std::size_t) { return GameOutcome::CandidateLoss; };
    const auto losing = run_league_cycle(request);
    require(losing.update.decision == TuningDecision::Hold, "a losing league must hold");
    require(losing.update.parameter.value == 0.5, "a losing league must keep the current value");
}

// {
//   責務: [test_invalid_inputs_are_rejected: 対局数0と callback 無しを拒否することを検査する],
//   処理: [1: 対局数0を invalid_argument で拒否する] [2: callback が無ければ invalid_argument で拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_invalid_inputs_are_rejected() {
    LeagueCycleRequest request;
    request.parameter = make_parameter();
    request.play = [](GamePhase, std::size_t) { return GameOutcome::Draw; };
    bool rejected = false;
    try {
        static_cast<void>(run_league_cycle(request));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero games must be rejected");

    request.games = 2;
    request.play = nullptr;
    rejected = false;
    try {
        static_cast<void>(run_league_cycle(request));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a missing play callback must be rejected");
}

} // namespace

int main() {
    try {
        test_phase_alternation();
        test_cycle_alternates_and_counts();
        test_repeated_cycles_adjust();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "sabaku league test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sabaku league test passed\n";
    return 0;
}
