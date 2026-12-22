#pragma once

// {
//   責務: [砂漠のおてんば姫（#304）段階2のリーグ1サイクルを提供する。guided search と自己対局を1局ずつ交互に実行し、集計から設定値の自動調整（update_parameter）を1回行う],
//   依存: [kadoka_shogi_sabaku の sabaku_core（update_parameter・AbObservation・TuningPolicy）。対局の実行は呼び出し側の callback]
// }

#include "kadoka/sabaku/sabaku_core.hpp"

#include <cstddef>
#include <functional>

namespace kadoka::sabaku {

// {
//   責務: [GamePhase: 1局が guided search と自己対局のどちらで行われたかを表す],
//   補足: [GuidedSearch: 探索（guided search）で指した局] [SelfPlay: 自己対局で生成した局]
// }
enum class GamePhase { GuidedSearch, SelfPlay };

// {
//   責務: [GameOutcome: 1局の結果を試行値（候補側）から見て表す],
//   補足: [CandidateWin: 候補側の勝ち] [CandidateLoss: 候補側の負け] [Draw: 引き分け（勝率計算では0.5勝）]
// }
enum class GameOutcome { CandidateWin, CandidateLoss, Draw };

// {
//   責務: [LeagueCycleRequest: リーグ1サイクルの入力（対局数・対局の実行 callback・調整する設定・採否の基準）を保持する],
//   フィールド: [games: 1サイクルの対局数（1以上。0なら invalid_argument）]
//              [play: 第 index 局を phase の種類で1局行い、結果を返す callback（index は 0 始まり）]
//              [parameter: 現在の設定] [policy: 採否の基準（最少対局数・採用の余裕）]
// }
struct LeagueCycleRequest {
    std::size_t games = 0;
    std::function<GameOutcome(GamePhase phase, std::size_t index)> play;
    TuningParameter parameter;
    TuningPolicy policy;
};

// {
//   責務: [LeagueCycleResult: リーグ1サイクルの集計（探索局・自己対局・全体）と自動調整の結果を保持する],
//   フィールド: [guided_search: guided search で指した局の集計] [self_play: 自己対局の集計]
//              [total: 全局の集計（update_parameter に渡した値）] [update: 更新後の設定と採否]
// }
struct LeagueCycleResult {
    AbObservation guided_search;
    AbObservation self_play;
    AbObservation total;
    TuningUpdate update;
};

// {
//   責務: [phase_for_game: 第 index 局（0始まり）の種類を決める。偶数局は guided search、奇数局は自己対局とし交互に並べる],
//   処理: [1: index が偶数なら GuidedSearch を返す] [2: 奇数なら SelfPlay を返す],
//   引数: [index: 0始まりの局番号],
//   戻り値: [phase: その局の種類],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] GamePhase phase_for_game(std::size_t index);

// {
//   責務: [record_outcome: 1局の結果を集計へ加える],
//   処理: [1: CandidateWin なら wins を増やす] [2: CandidateLoss なら losses を増やす] [3: Draw なら draws を増やす],
//   引数: [observation: 加算先の集計（参照で更新する）] [outcome: 1局の結果],
//   戻り値: [],
//   副作用: [observation を更新する],
//   エラー: [なし]
// }
void record_outcome(AbObservation& observation, GameOutcome outcome);

// {
//   責務: [run_league_cycle: guided search と自己対局を交互に games 局行い、全体の集計から update_parameter で設定を1回調整する。リーグを繰り返すたびに呼ぶことで自動調整する],
//   処理: [1: 対局数と callback を検査する] [2: 第 i 局を phase_for_game で決め play を呼ぶ] [3: 結果を種類別と全体に集計する]
//         [4: 全体の集計で update_parameter を呼ぶ] [5: 結果を返す（探索方策の更新は次サイクルの入力として呼び出し側が保存する）],
//   引数: [request: リーグ1サイクルの入力],
//   戻り値: [result: 集計と更新後の設定],
//   副作用: [play callback を games 回呼ぶ],
//   エラー: [games が0、play が空、または update_parameter の検査に違反すると invalid_argument]
// }
[[nodiscard]] LeagueCycleResult run_league_cycle(const LeagueCycleRequest& request);

} // namespace kadoka::sabaku
