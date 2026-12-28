#pragma once

#include "kadoka/league/rating_store.hpp"
#include "kadoka/match_result_store/match_result_store.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::league {

// {
//   責務: [RatingRecovery: 正本と照合して作り直したRatingStoreと、末尾へ追加適用した局数を返す（#562）]
//   フィールド: [store: 正本の確定結果をすべて反映したRatingStore] [recovered: 今回追加適用した対局数]
// }
struct RatingRecovery {
    RatingStore store;
    std::size_t recovered = 0;
};

// {
//   責務: [recover_rating_store: 確定結果の正本とRating履歴を照合し、未反映の末尾だけを適用する（#562）]
//   処理: [1: 正本の対局IDの重複を拒否し、未完了の対局を除く 2: Rating履歴が正本の先頭部分と順序どおり一致するか検査する 3: 残りを正本の順に適用する]
//   引数: [current: 照合するRatingStore（空の履歴なら全件を再構築する）] [records: MatchResultStore::load()が返す保存順の一覧]
//   戻り値: [正本と一致するRatingStoreと追加適用した局数]
//   例外: [std::runtime_error: 重複ID、履歴と正本の矛盾や順序違い、正本の欠落、未知の参加者、不正な対局ID]
//   副作用: [なし。currentは変更しない]
// }
[[nodiscard]] RatingRecovery recover_rating_store(const RatingStore& current,
                                                  const std::vector<match_result_store::MatchRecord>& records);

} // namespace kadoka::league
