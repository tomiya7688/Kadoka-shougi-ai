#include "kadoka/league/rating_rebuild.hpp"

#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::league {
namespace {

// {
//   責務: [to_outcome: 正本の確定した1局をRatingStoreの入力へ変換する]
//   引数: [record: resultがincompleteでない対局レコード]
//   戻り値: [対局ID・先後手・結果を写したGameOutcome]
//   例外: [std::runtime_error: resultが確定結果でない]
// }
GameOutcome to_outcome(const match_result_store::MatchRecord& record) {
    using match_result_store::MatchResult;
    GameOutcome outcome{record.match_id, {record.sente}, {record.gote}, GameResult::draw};
    switch (record.result) {
    case MatchResult::win_sente:
        outcome.result = GameResult::black_win;
        return outcome;
    case MatchResult::win_gote:
        outcome.result = GameResult::white_win;
        return outcome;
    case MatchResult::draw:
        return outcome;
    case MatchResult::incomplete:
        break;
    }
    throw std::runtime_error("match result is not final: " + record.match_id);
}

} // namespace

// {
//   責務: [recover_rating_store: 確定結果の正本とRating履歴を照合し、未反映の末尾だけを適用する（#562）]
//   処理: [1: 正本の重複IDを拒否して未完了を除く 2: 履歴が正本の先頭部分か検査する 3: 残りを順に適用する]
//   引数: [current: 照合するRatingStore] [records: 保存順の正本]
//   戻り値: [正本と一致するRatingStoreと追加適用した局数]
//   例外: [std::runtime_error: 正本またはRating履歴の破損]
// }
RatingRecovery recover_rating_store(const RatingStore& current,
                                    const std::vector<match_result_store::MatchRecord>& records) {
    std::set<std::string> seen_ids;
    std::vector<GameOutcome> confirmed;
    for (const match_result_store::MatchRecord& record : records) {
        if (!seen_ids.insert(record.match_id).second)
            throw std::runtime_error("duplicate match ID in confirmed records: " + record.match_id);
        if (record.result != match_result_store::MatchResult::incomplete)
            confirmed.push_back(to_outcome(record));
    }
    const auto& history = current.history();
    // 履歴の方が長い場合は正本の末尾が失われているので、自動で合わせずに失敗させる
    if (history.size() > confirmed.size())
        throw std::runtime_error("confirmed records are missing games that the rating history contains");

    RatingRecovery recovery{current, confirmed.size() - history.size()};
    try {
        for (std::size_t index = 0; index < history.size(); ++index) {
            if (game_result_hash(confirmed[index]) != history[index].result_hash)
                throw std::runtime_error("rating history differs from confirmed records at match ID: " +
                                         history[index].match_id);
        }
        // 対局IDは一意で先頭部分は一致済みなので、残りはすべて新規の適用になる
        for (std::size_t index = history.size(); index < confirmed.size(); ++index)
            recovery.store.record_result(confirmed[index]);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string("invalid confirmed record: ") + error.what());
    }
    return recovery;
}

} // namespace kadoka::league
