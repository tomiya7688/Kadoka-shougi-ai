#pragma once

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::amber_forest {

// {"責務": {"kFeatureSchema": "特徴の並びと意味の版。変更時は版を上げる（#559）"}}
inline constexpr const char* kFeatureSchema = "amber_features_v1";

// {"責務": {"kPositionFeatureCount": "局面特徴の次元（盤上28、持ち駒14、駒価値差1、玉位置4、玉周り2、王手1、手数1）"}}
inline constexpr std::size_t kPositionFeatureCount = 51;

// {"責務": {"kMoveFeatureCount": "着手特徴の次元（局面特徴の差分と、打ち・成り・取った駒の価値・王手・移動先の段と筋）"}}
inline constexpr std::size_t kMoveFeatureCount = kPositionFeatureCount + 6;

// {"責務": {"FeatureVector": "整数だけの固定特徴ベクトル。整数にすることで量子化した分岐が誤差なしになる"}}
using FeatureVector = std::vector<std::int32_t>;

/*
{
  "責務": { "position_features": "指定した側の視点の局面特徴を作る" },
  "処理": ["盤上の駒数（視点側14種、相手側14種）、持ち駒数、駒価値差、玉の段と筋（視点側から見た向き）、玉の隣の味方の数、王手、手数を順に並べる"],
  "引数": { "position": "局面", "view": "視点の側" },
  "戻り値": { "features": "長さ kPositionFeatureCount の特徴" }
}
*/
[[nodiscard]] FeatureVector position_features(const shogi::Position& position, shogi::Color view);

/*
{
  "責務": { "move_features": "合法手の着手特徴を指す側の視点で作る" },
  "処理": ["着手後の局面特徴から着手前の局面特徴を引き、打ち・成り・取った駒の価値・王手・移動先の段と筋を続ける"],
  "引数": { "position": "着手前の局面", "move": "position の合法手" },
  "戻り値": { "features": "長さ kMoveFeatureCount の特徴" }
}
*/
[[nodiscard]] FeatureVector move_features(const shogi::Position& position, const shogi::Move& move);

/*
{
  "責務": { "to_real": "整数特徴を学習部品が使う実数の列へ変換する" },
  "引数": { "features": "整数特徴" },
  "戻り値": { "values": "同じ並びの実数" }
}
*/
[[nodiscard]] std::vector<double> to_real(const FeatureVector& features);

} // namespace kadoka::amber_forest
