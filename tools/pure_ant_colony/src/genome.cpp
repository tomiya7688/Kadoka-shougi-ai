#include "kadoka/ant_colony/genome.hpp"

#include <bit>
#include <cmath>

namespace kadoka::ant_colony {

namespace {

/*
{
  "責務": "正の有限値かを調べる",
  "引数": { "value": "調べる値" },
  "戻り値": { "ok": "正の有限値ならtrue" }
}
*/
bool is_positive_finite(double value) {
    return std::isfinite(value) && value > 0.0;
}

/*
{
  "責務": "0以上1以下の有限値かを調べる",
  "引数": { "value": "調べる値" },
  "戻り値": { "ok": "範囲内ならtrue" }
}
*/
bool is_ratio(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

/*
{
  "責務": "遺伝子の範囲を順に調べる",
  "処理": ["1: 正の値の項目を調べる", "2: 割合の項目を調べる", "3: 外れた最初の項目名を返す"]
}
*/
std::optional<std::string> validate_genome(const AntGenome& genome) {
    if (!is_positive_finite(genome.sensor_radius)) {
        return std::string("sensor_radius: 0より大きい有限値が必要です");
    }
    if (!is_positive_finite(genome.max_speed)) {
        return std::string("max_speed: 0より大きい有限値が必要です");
    }
    if (!is_ratio(genome.turn_rate)) {
        return std::string("turn_rate: 0以上1以下が必要です");
    }
    if (!is_ratio(genome.pheromone_deposit)) {
        return std::string("pheromone_deposit: 0以上1以下が必要です");
    }
    if (!is_ratio(genome.persistence)) {
        return std::string("persistence: 0以上1以下が必要です");
    }
    if (!is_ratio(genome.noise)) {
        return std::string("noise: 0以上1以下が必要です");
    }
    return std::nullopt;
}

/*
{
  "責務": "遺伝子の値をFNV-1aで混ぜてハッシュにする",
  "処理": ["1: フィールドの順に double のビット列を取る", "2: 8bitずつFNV-1aで混ぜる"]
}
*/
std::uint64_t genome_hash(const AntGenome& genome) {
    constexpr std::uint64_t kOffset = 0xCBF29CE484222325ULL;
    constexpr std::uint64_t kPrime = 0x100000001B3ULL;
    const double fields[] = {genome.sensor_radius,     genome.turn_rate,   genome.max_speed,
                             genome.pheromone_deposit, genome.persistence, genome.noise};
    std::uint64_t hash = kOffset;
    for (const double field : fields) {
        const std::uint64_t bits = std::bit_cast<std::uint64_t>(field);
        for (int shift = 0; shift < 64; shift += 8) {
            hash ^= (bits >> shift) & 0xFFU;
            hash *= kPrime;
        }
    }
    return hash;
}

} // namespace kadoka::ant_colony
