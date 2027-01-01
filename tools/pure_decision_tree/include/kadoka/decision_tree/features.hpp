#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace kadoka::shogi::decision_tree {

// 特徴の件数（schema v1。盤面 28 + 持駒 14 + 手番 1 = 43、#476）
inline constexpr std::size_t kFeatureCount = 43;

// 特徴の配置を表す名前。モデルと一緒に記録し、配置が変わったら名前も変える
inline constexpr std::string_view kFeatureSchema = "position_v1";

/*
{
  "責務": { "extract_features": "局面を手番視点の固定特徴ベクトルにする" },
  "処理": [
    "盤上の駒を、手番側と相手側に分け、駒の種類ごとに枚数を数える（index 0-13 が手番側、14-27 が相手側）",
    "持駒の枚数を手番側・相手側の順に入れる（index 28-34 が手番側、35-41 が相手側）",
    "手番が後手なら index 42 を 1 にする"
  ],
  "引数": { "position": "特徴を作る局面（変更しない）" },
  "戻り値": { "features": "kFeatureCount 件の特徴。欠損は無く、全て有限値" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "なし": "局面が合法であれば例外は出ない" },
  "補足": ["特徴は手番視点なので、後継局面の予測値は符号を反転して根の手番側の値にする"]
}
*/
[[nodiscard]] std::array<double, kFeatureCount> extract_features(const Position& position);

} // namespace kadoka::shogi::decision_tree
