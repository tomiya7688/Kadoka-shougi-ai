#pragma once

#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/match_result_store/match_result_store.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::league {

// {
//   責務: [RebuiltGame: 再構築で読んだ確定記録1局の対局ID・順序・参加者版・結果を保持する]
//   フィールド: [order: 正本内の順序（1始まり）] [match_id: 対局ID] [black: 先手ID] [white: 後手ID]
//   [black_version: 先手のモデル版] [white_version: 後手のモデル版] [result: 確定記録の結果] [rated: ratingへ反映したか]
// }
struct RebuiltGame {
    std::uint64_t order = 0;
    std::string match_id;
    best::ParticipantId black;
    best::ParticipantId white;
    std::string black_version;
    std::string white_version;
    match_result_store::MatchResult result = match_result_store::MatchResult::incomplete;
    bool rated = false;
};

// {
//   責務: [RatingRebuild: 確定記録から再構築したratingと、読んだ対局および末尾復旧の報告を返す]
//   フィールド: [store: 再構築したRatingStore] [games: 正本順の対局一覧] [discarded_partial_tail: 書きかけの末尾行を除外したか]
//   [valid_bytes: 正本の先頭から有効なbyte数。末尾復旧時の切り詰め位置]
// }
struct RatingRebuild {
    RatingStore store;
    std::vector<RebuiltGame> games;
    bool discarded_partial_tail = false;
    std::uintmax_t valid_bytes = 0;
};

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
[[nodiscard]] RatingRebuild rebuild_rating_store(const std::filesystem::path& log_path,
                                                 const best::ParticipantRegistry& registry,
                                                 const std::vector<MatchConfig>& plan,
                                                 const std::optional<std::string>& checkpoint = std::nullopt);

} // namespace kadoka::league
