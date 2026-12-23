#pragma once

// {
//   責務: [砂漠のおてんば姫（#304）の対局 callback 接続を提供する。Runtime の headless 対局（run_headless_match）の結果を候補側から見た勝ち・負け・引き分けに直し、リーグ1サイクルの play callback として渡せる形にする],
//   依存: [kadoka_shogi_sabaku（GamePhase・GameOutcome）] [kadoka_shogi_runtime（run_headless_match・MatchLimits）] [kadoka_shogi_sabaku_adapter（SabakuEngine は呼び出し側が作る）]
// }

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/sabaku/sabaku_league.hpp"

#include <cstddef>
#include <functional>

namespace kadoka::sabaku {

// {
//   責務: [LeagueMatchPairing: 第 index 局で対局させる2つのエンジンと、候補側の手番を保持する],
//   フィールド: [black: 先手のエンジン（呼び出し側が所有し、対局中は生存させる）] [white: 後手のエンジン]
//              [candidate_is_black: 候補側が先手なら true。結果を候補側の勝敗へ直すのに使う]
// }
struct LeagueMatchPairing {
    shogi::Engine* black = nullptr;
    shogi::Engine* white = nullptr;
    bool candidate_is_black = true;
};

// {
//   責務: [LeaguePairingFunction: 局の種類（GamePhase）と局番号（0始まり）から、その局のエンジンと候補側の手番を決める関数の型],
//   戻り値: [pairing: その局の対局設定]
// }
using LeaguePairingFunction = std::function<LeagueMatchPairing(GamePhase phase, std::size_t index)>;

// {
//   責務: [LeagueMatchConfig: 対局 callback の入力（開始局面・対局の制限・局ごとの対局設定）を保持する],
//   フィールド: [initial_position: 全局の開始局面（既定は平手）] [limits: Runtime の対局制限（手数上限・試行回数など）]
//              [pair: 局ごとの対局設定を決める関数（空なら invalid_argument）]
// }
struct LeagueMatchConfig {
    shogi::Position initial_position = shogi::Position::startpos();
    shogi::runtime::MatchLimits limits{};
    LeaguePairingFunction pair;
};

// {
//   責務: [to_candidate_outcome: Runtime の対局結果を候補側から見た GameOutcome に直す],
//   処理: [1: 先手勝ち・後手勝ちを候補側の手番と照らして勝ち・負けにする] [2: 引き分けは Draw にする]
//         [3: 千日手（ReplayRequired かつ Repetition）は Draw にする（#304 暫定、段階4）]
//         [4: その他の決着していない結果（手数上限・入玉宣言など）は例外にする],
//   引数: [outcome: Runtime の対局結果（結果と終局理由）] [candidate_is_black: 候補側が先手なら true],
//   戻り値: [outcome: 候補側から見た結果],
//   副作用: [なし],
//   エラー: [千日手以外の決着していない結果は runtime_error]
// }
[[nodiscard]] GameOutcome to_candidate_outcome(const shogi::runtime::GameOutcome& outcome, bool candidate_is_black);

// {
//   責務: [make_match_play: リーグ1サイクルの play callback を作る。局ごとに Runtime の headless 対局を1局行い、候補側の結果を返す],
//   処理: [1: pair が空なら例外にする] [2: 局ごとに pair で対局設定を決める] [3: エンジンが空なら例外にする]
//         [4: run_headless_match で1局行う] [5: to_candidate_outcome で候補側の結果にする],
//   引数: [config: 対局 callback の入力],
//   戻り値: [play: リーグ1サイクルの play callback（LeagueCycleRequest::play に渡す）],
//   副作用: [返した callback を呼ぶと対局を1局行う。エンジンの search を呼ぶ],
//   エラー: [pair が空・エンジンが空なら invalid_argument、決着していない結果は runtime_error]
// }
[[nodiscard]] std::function<GameOutcome(GamePhase, std::size_t)> make_match_play(LeagueMatchConfig config);

} // namespace kadoka::sabaku
