#include "kadoka/sabaku/sabaku_match.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::sabaku {

// {
//   責務: [to_candidate_outcome: Runtime の対局結果を候補側から見た GameOutcome に直す],
//   処理: [1: 先手勝ち・後手勝ちを候補側の手番と照らして勝ち・負けにする] [2: 引き分けは Draw にする]
//         [3: 決着していない結果（ReplayRequired・Unresolved）は例外にする（千日手の扱いは段階4）],
//   引数: [result: Runtime の対局結果] [candidate_is_black: 候補側が先手なら true],
//   戻り値: [outcome: 候補側から見た結果],
//   副作用: [なし],
//   エラー: [決着していない結果は runtime_error]
// }
GameOutcome to_candidate_outcome(const shogi::runtime::GameResult result, const bool candidate_is_black) {
    switch (result) {
    case shogi::runtime::GameResult::BlackWin:
        return candidate_is_black ? GameOutcome::CandidateWin : GameOutcome::CandidateLoss;
    case shogi::runtime::GameResult::WhiteWin:
        return candidate_is_black ? GameOutcome::CandidateLoss : GameOutcome::CandidateWin;
    case shogi::runtime::GameResult::Draw:
        return GameOutcome::Draw;
    case shogi::runtime::GameResult::ReplayRequired:
    case shogi::runtime::GameResult::Unresolved:
        // 千日手などの扱いは段階4の未完了項目のため、決着していない結果を黙って勝敗に数えない
        throw std::runtime_error("league match ended without a decided result");
    }
    throw std::runtime_error("league match result is unknown");
}

// {
//   責務: [make_match_play: リーグ1サイクルの play callback を作る。局ごとに Runtime の headless 対局を1局行い、候補側の結果を返す],
//   処理: [1: pair が空なら例外にする] [2: 局ごとに pair で対局設定を決める] [3: エンジンが空なら例外にする]
//         [4: run_headless_match で1局行う] [5: to_candidate_outcome で候補側の結果にする],
//   引数: [config: 対局 callback の入力],
//   戻り値: [play: リーグ1サイクルの play callback（LeagueCycleRequest::play に渡す）],
//   副作用: [返した callback を呼ぶと対局を1局行う。エンジンの search を呼ぶ],
//   エラー: [pair が空・エンジンが空なら invalid_argument、決着していない結果は runtime_error]
// }
std::function<GameOutcome(GamePhase, std::size_t)> make_match_play(LeagueMatchConfig config) {
    if (!config.pair)
        throw std::invalid_argument("match play requires a pairing function");

    return [config](const GamePhase phase, const std::size_t index) {
        const LeagueMatchPairing pairing = config.pair(phase, index);
        if (pairing.black == nullptr || pairing.white == nullptr)
            throw std::invalid_argument("match play requires both engines");

        const shogi::runtime::MatchResult match =
            shogi::runtime::run_headless_match(*pairing.black, *pairing.white, config.initial_position, config.limits);
        return to_candidate_outcome(match.outcome.result, pairing.candidate_is_black);
    };
}

} // namespace kadoka::sabaku
