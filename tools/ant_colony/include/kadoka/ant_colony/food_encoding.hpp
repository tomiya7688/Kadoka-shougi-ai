#pragma once

#include "kadoka/ant_colony/ant_world.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::ant_colony {

// 環境符号化の版。特徴の定義や配置規則を変えたら必ず上げる。 (#324)
inline constexpr std::string_view kFoodEncodingVersion = "food_encoding_v1";

/*
{
  "責務": { "FoodEntry": "1つの合法手と、それに対応する餌（food_id）を保持する" },
  "フィールド": {
    "food_id": "餌の識別子。USI文字列順の添字",
    "move_usi": "対応する合法手のUSI文字列",
    "move": "対応する合法手",
    "slot": "配置される格子の位置の添字（layout により順列になる）",
    "features": "客観的な特徴（捕獲・成り・駒打ち・駒種）",
    "site": "物理世界での餌（位置・半径・特徴）"
  },
  "処理": ["値を保持する"],
  "補足": ["評価値は含まない。手の良し悪しを符号化しない"]
}
*/
struct FoodEntry {
    std::size_t food_id{0};
    std::string move_usi{};
    kadoka::shogi::Move move{};
    std::size_t slot{0};
    std::array<double, kFoodFeatureCount> features{};
    FoodSite site{};
};

/*
{
  "責務": { "FoodMapping": "合法手と餌の全単射、および物理世界での配置を保持する" },
  "フィールド": {
    "entries": "food_id 順の餌一覧",
    "layout_seed": "配置の順列を決めた seed。0 は恒等配置"
  },
  "処理": ["餌の一覧を返す", "food_id から合法手を引く", "全単射を検査する"],
  "補足": ["合法手一覧が与えられる点は、他のAIの合法手学習とは別の前提である (#324)"]
}
*/
struct FoodMapping {
    std::vector<FoodEntry> entries{};
    std::uint64_t layout_seed{0};

    // 責務: 物理世界へ渡す餌の一覧を作る
    // 戻り値: food_id 順の FoodSite
    [[nodiscard]] std::vector<FoodSite> sites() const;

    // 責務: food_id から合法手を返す
    // 引数: food_id は餌の識別子
    // 戻り値: 対応する合法手
    // エラー: 範囲外の food_id のとき std::out_of_range
    [[nodiscard]] const kadoka::shogi::Move& move_of(std::size_t food_id) const;

    // 責務: 餌と合法手が1対1に対応しているかを検査する
    // 戻り値: 全単射なら true
    [[nodiscard]] bool is_bijection() const;

    // 責務: 配置と合法手の並びから、判定の再現に使う署名を作る
    // 戻り値: 64bit の署名
    [[nodiscard]] std::uint64_t signature() const;
};

/*
{
  "責務": { "encode_move_features": "合法手1つを、客観的な4つの特徴へ変換する" },
  "処理": [
    "着手先に相手の駒があれば捕獲とみなす",
    "成りの有無と駒打ちの有無を読む",
    "動かす駒の種類を0から1へ正規化する"
  ],
  "引数": { "position": "着手前の局面", "move": "符号化する合法手" },
  "戻り値": { "features": "[捕獲, 成り, 駒打ち, 駒種の正規化値] の配列" },
  "補足": ["手番の色を使って捕獲を判定する（先後反転に対応する）", "評価値は計算しない"]
}
*/
[[nodiscard]] std::array<double, kFoodFeatureCount> encode_move_features(const kadoka::shogi::Position& position,
                                                                         const kadoka::shogi::Move& move);

/*
{
  "責務": { "build_food_mapping": "合法手を餌へ対応付け、seed に応じた順列で物理位置へ配置する" },
  "処理": [
    "合法手をUSI文字列順に並べて food_id を振る",
    "USI文字列の重複があれば失敗させる",
    "格子を正方形に並べ、layout_seed が 0 なら恒等、それ以外は seed から作った順列で割り当てる",
    "到達半径は格子間隔に spec の倍率を掛けて決める"
  ],
  "引数": { "position": "局面", "layout_seed": "配置の順列の seed（0は恒等）", "spec": "盤面設定" },
  "戻り値": { "mapping": "全単射の餌の対応" },
  "エラー": { "std::runtime_error": "合法手の USI 文字列が重複するとき（FOOD_MAPPING_ERROR）", "std::invalid_argument": "合法手が無いとき" },
  "補足": ["同じ合法手の集合なら、USI文字列順の food_id は生成順に依存しない"]
}
*/
[[nodiscard]] FoodMapping build_food_mapping(const kadoka::shogi::Position& position, std::uint64_t layout_seed,
                                             const WorldSpec& spec = WorldSpec{});

} // namespace kadoka::ant_colony
