#pragma once

#include "kadoka/league/rating_store.hpp"
#include "kadoka/match_result_store/match_result_store.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::league {

// {
//   責務: [rebuild_rating_store: 確定結果の正本（対局結果ストアの保存順の一覧）からRatingStoreを作り直す（#562）]
//   引数: [participants: rating対象の参加者ID（版を含むhash）] [records: MatchResultStore::load()が返す保存順の一覧]
//   戻り値: [incompleteを除く全対局を保存順にcommitしたRatingStore]
//   エラー: [std::runtime_error: 対局IDの重複、未知の参加者、RatingStoreが受け付けない内容のとき]
//   副作用: [なし]
// }
[[nodiscard]] RatingStore rebuild_rating_store(const std::vector<best::ParticipantId>& participants,
                                               const std::vector<match_result_store::MatchRecord>& records);

// {
//   責務: [recover_rating_store: 保存済みRatingStoreを正本と照合し、末尾の未反映分だけを適用する（#562）]
//   処理: [1: 履歴が正本の確定結果の先頭部分と対局ID・順序・参加者・結果まで一致するか調べる] [2: 残りを保存順にcommitする]
//   引数: [store: deserialize_rating_store()などで復元した保存済みの状態] [records: 正本の保存順の一覧]
//   戻り値: [新たに適用した対局数]
//   エラー: [std::runtime_error: 正本の不正、履歴との不一致、正本が履歴より短い（末尾の欠落）とき]
//   副作用: [全件成功時だけstoreを更新する。例外時は変えない]
// }
std::size_t recover_rating_store(RatingStore& store, const std::vector<match_result_store::MatchRecord>& records);

} // namespace kadoka::league
