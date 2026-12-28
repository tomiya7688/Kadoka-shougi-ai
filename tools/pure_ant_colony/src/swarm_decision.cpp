#include "kadoka/ant_colony/swarm_decision.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::ant_colony {

namespace {

/*
{
  "責務": "seedから決まる64bitの擬似乱数を1つ作る（splitmix64）",
  "引数": { "seed": "乱数seed" },
  "戻り値": { "value": "擬似乱数の値" },
  "副作用": "なし"
}
*/
std::uint64_t splitmix64(std::uint64_t seed) {
    std::uint64_t z = seed + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

} // namespace

/*
{
  "責務": "アリ数が最大の餌を選ぶ",
  "処理": [
    "1: 空を拒否する",
    "2: 最大値と、その値を持つ餌IDを昇順に集める",
    "3: LowestFoodId なら先頭、Seeded なら splitmix64 の値を同点数で割った添字を選ぶ"
  ]
}
*/
SwarmDecision select_food(const std::vector<std::uint64_t>& ant_counts, TieBreak tie_break, std::uint64_t seed) {
    if (ant_counts.empty()) {
        throw std::invalid_argument("select_food: 餌が1つもありません");
    }
    const std::uint64_t best = *std::max_element(ant_counts.begin(), ant_counts.end());
    std::vector<FoodId> tied;
    for (FoodId food = 0; food < ant_counts.size(); ++food) {
        if (ant_counts[food] == best) {
            tied.push_back(food);
        }
    }
    std::size_t pick = 0;
    if (tie_break == TieBreak::Seeded) {
        pick = static_cast<std::size_t>(splitmix64(seed) % tied.size());
    }
    SwarmDecision decision;
    decision.food_id = tied[pick];
    decision.ant_count = best;
    decision.tied_count = tied.size();
    return decision;
}

} // namespace kadoka::ant_colony
