#include "kadoka/league/rating_rebuild.hpp"

#include <set>
#include <stdexcept>
#include <string>

namespace kadoka::league {
namespace {

// {
//   責務: [confirmed_outcomes: 正本の一覧から確定した対局だけを保存順のGameOutcomeへ変換する]
//   引数: [records: 正本の保存順の一覧]
//   戻り値: [incompleteを除いた確定結果]
//   エラー: [std::runtime_error: 対局ID（incompleteを含む）が重複するとき]
// }
std::vector<GameOutcome> confirmed_outcomes(const std::vector<match_result_store::MatchRecord>& records) {
    using match_result_store::MatchResult;
    std::set<std::string> seen_ids;
    std::vector<GameOutcome> outcomes;
    for (const auto& record : records) {
        if (!seen_ids.insert(record.match_id).second)
            throw std::runtime_error("duplicate match ID in confirmed result log: " + record.match_id);
        GameResult result = GameResult::draw;
        switch (record.result) {
        case MatchResult::win_sente:
            result = GameResult::black_win;
            break;
        case MatchResult::win_gote:
            result = GameResult::white_win;
            break;
        case MatchResult::draw:
            break;
        case MatchResult::incomplete:
            continue;
        default:
            throw std::runtime_error("unknown result in confirmed result log: " + record.match_id);
        }
        outcomes.push_back({record.match_id, {record.sente}, {record.gote}, result});
    }
    return outcomes;
}

// {
//   責務: [apply_outcome: 正本の1局をcommitし、入力の不正を正本の破損として報告する]
//   引数: [store: 適用先] [outcome: 確定結果]
//   エラー: [std::runtime_error: RatingStoreが受け付けないとき]
// }
void apply_outcome(RatingStore& store, const GameOutcome& outcome) {
    try {
        store.record_result(outcome);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error("invalid confirmed result " + outcome.match_id + ": " + error.what());
    }
}

} // namespace

// {
//   責務: [rebuild_rating_store: 確定結果の正本からRatingStoreを作り直す（#562）]
//   引数: [participants: rating対象の参加者ID] [records: 正本の保存順の一覧]
//   戻り値: [再構築したRatingStore]
//   エラー: [std::runtime_error: 正本または参加者一覧が不正なとき]
// }
RatingStore rebuild_rating_store(const std::vector<best::ParticipantId>& participants,
                                 const std::vector<match_result_store::MatchRecord>& records) {
    RatingStore store = [&participants] {
        try {
            return RatingStore(participants);
        } catch (const std::invalid_argument& error) {
            throw std::runtime_error(std::string("invalid rating participants: ") + error.what());
        }
    }();
    for (const GameOutcome& outcome : confirmed_outcomes(records))
        apply_outcome(store, outcome);
    return store;
}

// {
//   責務: [recover_rating_store: 保存済みの履歴を正本と照合し、末尾の未反映分だけを適用する（#562）]
//   引数: [store: 保存済みの状態] [records: 正本の保存順の一覧]
//   戻り値: [新たに適用した対局数]
//   エラー: [std::runtime_error: 不一致や破損のとき。storeは変えない]
// }
std::size_t recover_rating_store(RatingStore& store, const std::vector<match_result_store::MatchRecord>& records) {
    const std::vector<GameOutcome> outcomes = confirmed_outcomes(records);
    const std::vector<RatingHistoryEntry>& history = store.history();
    const std::size_t saved = history.size();
    if (saved > outcomes.size())
        throw std::runtime_error("confirmed result log is shorter than the rating history");
    for (std::size_t index = 0; index < saved; ++index) {
        const RatingHistoryEntry& entry = history[index];
        const GameOutcome& expected = outcomes[index];
        if (entry.match_id != expected.match_id || entry.black.value != expected.black.value ||
            entry.white.value != expected.white.value || entry.result != expected.result)
            throw std::runtime_error("rating history does not match the confirmed result log at " + expected.match_id);
    }
    RatingStore next = store;
    for (std::size_t index = saved; index < outcomes.size(); ++index)
        apply_outcome(next, outcomes[index]);
    store = std::move(next);
    return outcomes.size() - saved;
}

} // namespace kadoka::league
