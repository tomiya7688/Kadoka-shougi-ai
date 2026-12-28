#pragma once

// {
//   責務: [共通の盤面APIから将棋の観測特徴を手番側の視点で取り出し、0以上1以下に正規化する（長老ピヨル #440）],
//   依存: [kadoka/fuzzy/feature_spec.hpp, kadoka_shogi_core（局面・利き判定）, kadoka_shogi_alpha_beta（駒の価値）]
// }

#include "kadoka/fuzzy/feature_spec.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::fuzzy {

/*
{
  "責務": { "ShogiFeature": "特徴の番号。規則の前件の input_index と保存形式の並びに使う" },
  "値": {
    "OwnKingThreat": "自玉と隣接升のうち敵の利きがある升の数",
    "EnemyKingThreat": "敵玉と隣接升のうち自分の利きがある升の数",
    "OwnKingEscape": "自玉の隣接升のうち味方の駒がなく敵の利きもない升の数",
    "MaterialBalance": "駒得（盤上と持ち駒の価値の差）",
    "ActivityBalance": "利きのある升の数の差（駒の活動性）",
    "HandBalance": "持ち駒の枚数の差",
    "AttackReach": "自分の利きが届いている敵の駒（玉以外）の数",
    "DefenseLink": "味方の利きがある自分の駒（玉以外）の割合",
    "Progress": "手数による局面の進行度"
  },
  "補足": ["手番は全特徴を手番側の視点にすることで表し、独立した特徴にはしない"]
}
*/
enum class ShogiFeature : std::size_t {
    OwnKingThreat,
    EnemyKingThreat,
    OwnKingEscape,
    MaterialBalance,
    ActivityBalance,
    HandBalance,
    AttackReach,
    DefenseLink,
    Progress,
};

// 特徴の数。ShogiFeature の値の数と一致させる。
inline constexpr std::size_t kShogiFeatureCount = 9;

// 特徴の仕様の版。抽出の定義を変えたら上げる。
inline constexpr int kShogiFeatureVersion = 1;

// {
//   責務: [shogi_feature_specs: 全特徴の名前・単位・範囲を番号順で返す],
//   引数: [],
//   戻り値: [kShogiFeatureCount 件の FeatureSpec],
//   処理: [1: 初回に固定の表を作る] [2: 参照を返す],
//   副作用: [なし],
//   補足: ["駒得 ±3000、活動性 ±40、持ち駒差 ±10、進行度 200手 などの範囲は暫定値（#440）"]
// }
const std::vector<FeatureSpec>& shogi_feature_specs();

// {
//   責務: [extract_shogi_features: 局面の特徴を手番側の視点で取り出して正規化する],
//   引数: [position: 局面（変更しない）],
//   戻り値: [特徴番号順の正規化値。求められない特徴（玉が無い等）は nullopt で、値0とは区別する],
//   処理: [1: 両者の利きの表を作る] [2: 玉周り・駒得・活動性・持ち駒・攻撃到達・守備連結・進行度を数える] [3: 仕様の範囲で正規化する],
//   副作用: [なし],
//   補足: ["利きは現在の盤上で判定し、玉が逃げた後の利きの変化は考えない。合法性と詰みは探索側の厳密な判定が優先する"]
// }
std::array<std::optional<double>, kShogiFeatureCount> extract_shogi_features(const shogi::Position& position);

} // namespace kadoka::fuzzy
