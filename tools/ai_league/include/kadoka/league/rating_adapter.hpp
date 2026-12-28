#pragma once

#include "kadoka/league/rating_store.hpp"
#include "kadoka/match_result_store/match_result_store.hpp"
#include "kadoka/runtime/game_outcome.hpp"

#include <optional>
#include <string>

namespace kadoka::league {

// {
//   責務: [confirmed_result: 実行結果のうち確定したものだけをrating用の結果へ変換する]
//   引数: [result: runtimeの対局結果]
//   戻り値: [確定結果。ReplayRequiredとUnresolvedは値なし]
// }
[[nodiscard]] std::optional<GameResult> confirmed_result(shogi::runtime::GameResult result) noexcept;

// {
//   責務: [confirmed_result: 対局記録の結果のうち確定したものだけをrating用の結果へ変換する]
//   引数: [result: 対局記録の結果]
//   戻り値: [確定結果。incompleteは値なし]
// }
[[nodiscard]] std::optional<GameResult> confirmed_result(match_result_store::MatchResult result) noexcept;

// {
//   責務: [rating_pool_id: 対局記録の持ち時間設定とルール識別子からRating Pool IDを決定する]
//   引数: [time_config: 持ち時間設定] [rules: 呼び出し側が決めるルール識別子]
//   戻り値: [Pool ID]
//   例外: [std::invalid_argument: rulesが空か不正、または秒読みと一手時間の指定が一つだけでない]
// }
[[nodiscard]] std::string rating_pool_id(const match_result_store::TimeConfig& time_config, const std::string& rules);

// {
//   責務: [rating_outcome: 対局記録1件をRatingStoreの入力へ変換し、未決着は除外する]
//   引数: [record: 対局記録] [attempt_id: 結果を確定した試行のID] [rules: ルール識別子]
//   戻り値: [確定していればGameOutcome、incompleteなら値なし]
//   例外: [std::invalid_argument: 対局記録が不正、またはrulesが不正。ID形式はcommit時に検査する]
// }
[[nodiscard]] std::optional<GameOutcome> rating_outcome(const match_result_store::MatchRecord& record,
                                                        const std::string& attempt_id, const std::string& rules);

} // namespace kadoka::league
