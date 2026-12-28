#include "kadoka/league/rating_adapter.hpp"

#include <map>
#include <stdexcept>

namespace kadoka::league {

// {
//   責務: [confirmed_result: 実行結果のうち確定したものだけをrating用の結果へ変換する]
//   引数: [result: runtimeの対局結果]
//   戻り値: [確定結果。未決着は値なし]
// }
std::optional<GameResult> confirmed_result(shogi::runtime::GameResult result) noexcept {
    switch (result) {
    case shogi::runtime::GameResult::BlackWin:
        return GameResult::black_win;
    case shogi::runtime::GameResult::WhiteWin:
        return GameResult::white_win;
    case shogi::runtime::GameResult::Draw:
        return GameResult::draw;
    case shogi::runtime::GameResult::ReplayRequired:
    case shogi::runtime::GameResult::Unresolved:
        break;
    }
    return std::nullopt;
}

// {
//   責務: [confirmed_result: 対局記録の結果のうち確定したものだけをrating用の結果へ変換する]
//   引数: [result: 対局記録の結果]
//   戻り値: [確定結果。incompleteは値なし]
// }
std::optional<GameResult> confirmed_result(match_result_store::MatchResult result) noexcept {
    switch (result) {
    case match_result_store::MatchResult::win_sente:
        return GameResult::black_win;
    case match_result_store::MatchResult::win_gote:
        return GameResult::white_win;
    case match_result_store::MatchResult::draw:
        return GameResult::draw;
    case match_result_store::MatchResult::incomplete:
        break;
    }
    return std::nullopt;
}

// {
//   責務: [rating_pool_id: 持ち時間設定とルール識別子からRating Pool IDを決定する]
//   引数: [time_config: 持ち時間設定] [rules: ルール識別子]
//   戻り値: [Pool ID]
//   例外: [std::invalid_argument: rulesが空か不正、または時間指定が一つだけでない]
// }
std::string rating_pool_id(const match_result_store::TimeConfig& time_config, const std::string& rules) {
    if (rules.empty())
        throw std::invalid_argument("rating pool rules must not be empty");
    if (time_config.byoyomi_ms.has_value() == time_config.per_move_ms.has_value())
        throw std::invalid_argument("exactly one of byoyomi_ms and per_move_ms is required");
    std::map<std::string, std::string> conditions{{"main_ms", std::to_string(time_config.main_ms)}, {"rules", rules}};
    if (time_config.byoyomi_ms)
        conditions.emplace("byoyomi_ms", std::to_string(*time_config.byoyomi_ms));
    else
        conditions.emplace("per_move_ms", std::to_string(*time_config.per_move_ms));
    return rating_pool_id(conditions);
}

// {
//   責務: [rating_outcome: 対局記録1件をRatingStoreの入力へ変換し、未決着は除外する]
//   引数: [record: 対局記録] [attempt_id: 試行ID] [rules: ルール識別子]
//   戻り値: [確定していればGameOutcome、incompleteなら値なし]
//   例外: [std::invalid_argument: 対局記録またはrulesが不正]
// }
std::optional<GameOutcome> rating_outcome(const match_result_store::MatchRecord& record, const std::string& attempt_id,
                                          const std::string& rules) {
    match_result_store::validate_match_record(record);
    const std::optional<GameResult> result = confirmed_result(record.result);
    if (!result)
        return std::nullopt;
    return GameOutcome{record.match_id, attempt_id, {record.sente},
                       {record.gote},   *result,    rating_pool_id(record.time_config, rules)};
}

} // namespace kadoka::league
