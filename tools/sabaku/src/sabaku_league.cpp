#include "kadoka/sabaku/sabaku_league.hpp"

#include <stdexcept>

namespace kadoka::sabaku {

// {
//   責務: [phase_for_game: 第 index 局（0始まり）の種類を決める。偶数局は guided search、奇数局は自己対局とし交互に並べる],
//   処理: [1: index が偶数なら GuidedSearch を返す] [2: 奇数なら SelfPlay を返す],
//   引数: [index: 0始まりの局番号],
//   戻り値: [phase: その局の種類],
//   副作用: [なし],
//   エラー: [なし]
// }
GamePhase phase_for_game(const std::size_t index) {
    return index % 2 == 0 ? GamePhase::GuidedSearch : GamePhase::SelfPlay;
}

// {
//   責務: [record_outcome: 1局の結果を集計へ加える],
//   処理: [1: CandidateWin なら wins を増やす] [2: CandidateLoss なら losses を増やす] [3: Draw なら draws を増やす],
//   引数: [observation: 加算先の集計（参照で更新する）] [outcome: 1局の結果],
//   戻り値: [],
//   副作用: [observation を更新する],
//   エラー: [なし]
// }
void record_outcome(AbObservation& observation, const GameOutcome outcome) {
    switch (outcome) {
    case GameOutcome::CandidateWin:
        ++observation.wins;
        break;
    case GameOutcome::CandidateLoss:
        ++observation.losses;
        break;
    case GameOutcome::Draw:
        ++observation.draws;
        break;
    }
}

// {
//   責務: [run_league_cycle: guided search と自己対局を交互に games 局行い、全体の集計から update_parameter で設定を1回調整する。リーグを繰り返すたびに呼ぶことで自動調整する],
//   処理: [1: 対局数と callback を検査する] [2: 第 i 局を phase_for_game で決め play を呼ぶ] [3: 結果を種類別と全体に集計する]
//         [4: 全体の集計で update_parameter を呼ぶ] [5: 結果を返す],
//   引数: [request: リーグ1サイクルの入力],
//   戻り値: [result: 集計と更新後の設定],
//   副作用: [play callback を games 回呼ぶ],
//   エラー: [games が0、play が空、または update_parameter の検査に違反すると invalid_argument]
// }
LeagueCycleResult run_league_cycle(const LeagueCycleRequest& request) {
    if (request.games == 0)
        throw std::invalid_argument("league cycle must contain at least one game");
    if (!request.play)
        throw std::invalid_argument("league cycle requires a play callback");

    LeagueCycleResult result;
    for (std::size_t index = 0; index < request.games; ++index) {
        const GamePhase phase = phase_for_game(index);
        const GameOutcome outcome = request.play(phase, index);
        if (phase == GamePhase::GuidedSearch)
            record_outcome(result.guided_search, outcome);
        else
            record_outcome(result.self_play, outcome);
        record_outcome(result.total, outcome);
    }

    result.update = update_parameter(request.parameter, result.total, request.policy);
    return result;
}

} // namespace kadoka::sabaku
