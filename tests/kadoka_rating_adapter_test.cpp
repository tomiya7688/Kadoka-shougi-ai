#include "kadoka/league/rating_adapter.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証をテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
// }
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

} // namespace

// {
//   責務: [main: 未決着の除外、対局記録の変換、Pool条件の識別を検証する]
//   戻り値: [全検証成功時0]
// }
int main() {
    namespace league = kadoka::league;
    namespace runtime = kadoka::shogi::runtime;
    using kadoka::match_result_store::MatchRecord;
    using kadoka::match_result_store::MatchResult;

    expect(league::confirmed_result(runtime::GameResult::BlackWin) == league::GameResult::black_win &&
               league::confirmed_result(runtime::GameResult::WhiteWin) == league::GameResult::white_win &&
               league::confirmed_result(runtime::GameResult::Draw) == league::GameResult::draw,
           "decisive runtime results should be converted");
    expect(!league::confirmed_result(runtime::GameResult::ReplayRequired) &&
               !league::confirmed_result(runtime::GameResult::Unresolved),
           "replay and unresolved results should be excluded");

    const std::string first = "sha256:" + std::string(64, '1');
    const std::string second = "sha256:" + std::string(64, '2');
    MatchRecord record{
        "game-0001", first, second, {0, 1000, std::nullopt}, MatchResult::incomplete, "01ARZ3NDEKTSV4RRFFQ69G5FAV"};
    expect(!league::rating_outcome(record, "attempt-1", "standard"), "an incomplete record should be excluded");

    record.result = MatchResult::win_gote;
    const auto outcome = league::rating_outcome(record, "attempt-2", "standard");
    expect(outcome && outcome->result == league::GameResult::white_win && outcome->attempt_id == "attempt-2" &&
               outcome->black.value == first && outcome->white.value == second,
           "a decisive record should become a rating outcome");

    // 未決着の試行はcommitされないため、後の確定試行がそのまま反映される
    league::RatingStore store(std::vector<kadoka::best::ParticipantId>{{first}, {second}}, outcome->pool_id);
    expect(store.record_result(*outcome) == league::CommitStatus::applied,
           "the confirmed attempt should apply to its pool");

    auto per_move = record.time_config;
    per_move.byoyomi_ms.reset();
    per_move.per_move_ms = 1000;
    expect(league::rating_pool_id(per_move, "standard") != outcome->pool_id &&
               league::rating_pool_id(record.time_config, "other") != outcome->pool_id &&
               league::rating_pool_id(record.time_config, "standard") == outcome->pool_id,
           "time control and rules should identify the pool");
    try {
        (void)league::rating_outcome(record, "attempt-2", "");
    } catch (const std::invalid_argument&) {
        return 0;
    }
    throw std::runtime_error("empty rules should be rejected");
}
