#include "kadoka/league/rating_rebuild.hpp"

#include <cstddef>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::league {
namespace {

using match_result_store::MatchRecord;
using match_result_store::MatchResult;

// {
//   責務: [fail_at: 正本の行番号を付けて再構築の失敗を送出する]
//   引数: [line_number: 1始まりの行番号] [message: 破損の内容]
//   エラー: [std::runtime_error: 常に送出する]
// }
[[noreturn]] void fail_at(std::uint64_t line_number, const std::string& message) {
    throw std::runtime_error("match log line " + std::to_string(line_number) + ": " + message);
}

// {
//   責務: [same_record: 同じ対局IDを持つ2件が同一内容かを判定する]
//   引数: [left: 先の記録] [right: 後の記録]
//   戻り値: [全項目が一致すればtrue]
// }
bool same_record(const MatchRecord& left, const MatchRecord& right) {
    return match_result_store::serialize_match_record(left) == match_result_store::serialize_match_record(right);
}

// {
//   責務: [apply_record: 確定記録1件をRatingStoreへ反映する]
//   処理: [1: 未完了は反映しない] [2: 勝敗をGameResultへ変換してrecord_resultへ渡す]
//   引数: [store: 反映先] [record: 確定記録]
//   戻り値: [ratingへ反映したらtrue]
//   補足: [#546の対局ID冪等commitへの接続口。#546の取り込み後はこの呼出しへmatch_idを渡す]
// }
bool apply_record(RatingStore& store, const MatchRecord& record) {
    if (record.result == MatchResult::incomplete)
        return false;
    const GameResult result = record.result == MatchResult::win_sente
                                  ? GameResult::black_win
                                  : (record.result == MatchResult::win_gote ? GameResult::white_win : GameResult::draw);
    store.record_result({record.sente}, {record.gote}, result); // #546
    return true;
}

// {
//   責務: [verify_checkpoint: 保存済みratingの履歴が再構築した履歴の先頭と一致することを検査する]
//   引数: [rebuilt: 再構築したRatingStore] [checkpoint: 保存済みrating文書]
//   エラー: [std::runtime_error: 保存文書が不正、正本が保存文書より短い、または対局内容が食い違う]
// }
void verify_checkpoint(const RatingStore& rebuilt, const std::string& checkpoint) {
    const RatingStore saved = deserialize_rating_store(checkpoint);
    if (saved.history().size() > rebuilt.history().size())
        throw std::runtime_error("match log is shorter than the saved rating history");
    for (std::size_t index = 0; index < saved.history().size(); ++index) {
        const RatingHistoryEntry& expected = saved.history()[index];
        const RatingHistoryEntry& actual = rebuilt.history()[index];
        if (expected.black.value != actual.black.value || expected.white.value != actual.white.value ||
            expected.result != actual.result)
            throw std::runtime_error("match log contradicts saved rating history at game " + std::to_string(index + 1));
    }
}

} // namespace

// {
//   責務: [rebuild_rating_store: 対局結果の正本（JSON Lines）と対局計画からRatingStoreを再構築する]
//   処理: [1: 行ごとに読み、改行の無い壊れた末尾行だけを除外して報告する] [2: 対局IDの重複と矛盾を拒否する]
//   [3: 対局ID・先後が計画の同じ順序と一致することを検査する] [4: 未完了以外をrecord_resultで反映する]
//   [5: 保存済みratingがあれば、その履歴が再構築した履歴の先頭と一致することを検査する]
//   引数: [log_path: 対局結果の正本] [registry: 参加者と版] [plan: create_scheduleの対局順]
//   [checkpoint: 照合する保存済みkadoka.rating_store文書。無ければ照合しない]
//   戻り値: [再構築結果と末尾復旧の報告]
//   副作用: [なし。正本は書き換えない]
//   エラー: [std::runtime_error: 正本を読めない、行が壊れている、重複・矛盾・順序不一致、保存済みratingとの不一致]
// }
RatingRebuild rebuild_rating_store(const std::filesystem::path& log_path, const best::ParticipantRegistry& registry,
                                   const std::vector<MatchConfig>& plan, const std::optional<std::string>& checkpoint) {
    std::ifstream input(log_path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot open match log: " + log_path.string());

    RatingRebuild rebuild{RatingStore(registry), {}, false, 0};
    std::map<std::string, MatchRecord> seen;
    std::string line;
    std::uint64_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        // getlineが改行なしで終端に達した行は、追記の途中で中断した可能性がある
        const bool terminated = !input.eof();
        MatchRecord record;
        try {
            record = match_result_store::parse_match_record(line);
        } catch (const std::invalid_argument& error) {
            if (!terminated) {
                rebuild.discarded_partial_tail = true;
                break;
            }
            fail_at(line_number, std::string("corrupted record: ") + error.what());
        }

        const auto [previous, inserted] = seen.emplace(record.match_id, record);
        if (!inserted)
            fail_at(line_number, (same_record(previous->second, record) ? "duplicate match_id: "
                                                                        : "conflicting records for match_id: ") +
                                     record.match_id);
        const std::size_t position = rebuild.games.size();
        if (position >= plan.size())
            fail_at(line_number, "record exceeds the match plan: " + record.match_id);
        const MatchConfig& planned = plan[position];
        if (record.match_id != planned.match_id)
            fail_at(line_number,
                    "match order differs from the plan: expected " + planned.match_id + ", got " + record.match_id);
        if (record.sente != planned.black.value || record.gote != planned.white.value)
            fail_at(line_number, "participants contradict the plan for match_id: " + record.match_id);

        const auto black = registry.participants().find(record.sente);
        const auto white = registry.participants().find(record.gote);
        if (black == registry.participants().end() || white == registry.participants().end())
            fail_at(line_number, "unknown participant in match_id: " + record.match_id);
        const bool rated = apply_record(rebuild.store, record);
        rebuild.games.push_back({line_number, record.match_id, planned.black, planned.white,
                                 black->second.model_version, white->second.model_version, record.result, rated});
        rebuild.valid_bytes += line.size() + (terminated ? 1 : 0);
    }
    if (input.bad())
        throw std::runtime_error("failed to read match log: " + log_path.string());
    if (checkpoint.has_value())
        verify_checkpoint(rebuild.store, *checkpoint);
    return rebuild;
}

} // namespace kadoka::league
