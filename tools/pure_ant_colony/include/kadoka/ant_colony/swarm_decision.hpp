#pragma once

/*
{
  "責務": "各餌の周囲にいたアリ数から、最も多く集まった餌を選ぶ（Issue #324 の Swarm Decision）。盤面やアリの移動には依存しない",
  "依存": ["ant_colony/food_map.hpp"]
}
*/

#include "kadoka/ant_colony/food_map.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::ant_colony {

/*
{
  "責務": { "TieBreak": "アリ数が同じ餌が複数ある時に、どれを選ぶかの規則" },
  "値": {
    "LowestFoodId": "同点の中で最も小さい餌IDを選ぶ。seedを使わない",
    "Seeded": "同点の中から seed に従って1つ選ぶ。同じseedと同じ入力なら同じ結果になる"
  }
}
*/
enum class TieBreak : std::uint8_t {
    LowestFoodId,
    Seeded,
};

/*
{
  "責務": { "SwarmDecision": "餌の選択結果を保持する" },
  "フィールド": {
    "food_id": "選ばれた餌ID",
    "ant_count": "選ばれた餌のアリ数。0なら、どの餌にも集まらなかったことを表す",
    "tied_count": "アリ数が最大だった餌の数。2以上なら同点で、tie_break が選んだことを表す"
  },
  "補足": ["アリ数は呼び出し側（物理世界）が数える。同じアリの重複排除もその層の責務"]
}
*/
struct SwarmDecision {
    FoodId food_id = 0;
    std::uint64_t ant_count = 0;
    std::size_t tied_count = 1;
};

/*
{
  "責務": { "select_food": "餌ごとのアリ数の中で最大の餌を選ぶ（argmax population）" },
  "引数": {
    "ant_counts": "餌IDの順に並んだアリ数。添字が餌IDになる。空は不可",
    "tie_break": "同点の時の選び方",
    "seed": "TieBreak::Seeded の時に使う乱数seed。LowestFoodId の時は使わない"
  },
  "処理": [
    "1: アリ数の最大値を求める",
    "2: 最大値の餌IDを昇順に集める",
    "3: tie_break に従って1つ選ぶ（Seeded は splitmix64 で添字を決める）"
  ],
  "戻り値": { "decision": "選ばれた餌ID、そのアリ数、同点の数" },
  "エラー": "ant_counts が空なら std::invalid_argument を送出する",
  "副作用": ["なし。同じ引数なら同じ結果を返す"]
}
*/
SwarmDecision select_food(const std::vector<std::uint64_t>& ant_counts, TieBreak tie_break, std::uint64_t seed);

} // namespace kadoka::ant_colony
