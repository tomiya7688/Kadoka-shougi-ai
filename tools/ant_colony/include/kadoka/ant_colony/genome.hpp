#pragma once

#include "kadoka/ant_colony/ant_world.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace kadoka::ant_colony {

// 遺伝子の形式の版。遺伝子の並びや範囲を変えたら必ず上げる。 (#324)
inline constexpr std::string_view kGenomeSchemaVersion = "ant_genome_v1";

// 遺伝子の数。gene:: の添字と kGeneSpecs の並びは一致させる。 (#324)
inline constexpr std::size_t kGeneCount = 22;

// 遺伝子の添字。AntBehavior の項目と1対1で対応する。 (#324)
namespace gene {
inline constexpr std::size_t kMovementTendency = 0;
inline constexpr std::size_t kSpeed = 1;
inline constexpr std::size_t kAcceleration = 2;
inline constexpr std::size_t kTurningResponse = 3;
inline constexpr std::size_t kSensorAngle = 4;
inline constexpr std::size_t kSensorRange = 5;
inline constexpr std::size_t kFoodResponse = 6;
inline constexpr std::size_t kPheromoneSensitivity = 7;
inline constexpr std::size_t kPheromoneDepositRate = 8;
inline constexpr std::size_t kPheromoneTypePreference = 9;
inline constexpr std::size_t kNeighborAttraction = 10;
inline constexpr std::size_t kObstacleResponse = 11;
inline constexpr std::size_t kExplorationTendency = 12;
inline constexpr std::size_t kInertia = 13;
inline constexpr std::size_t kNoise = 14;
inline constexpr std::size_t kMemoryRate = 15;
inline constexpr std::size_t kDecisionThreshold = 16;
inline constexpr std::size_t kFoodChannelGain0 = 17;
inline constexpr std::size_t kAntCount = 21;
} // namespace gene

/*
{
  "責務": { "GeneSpec": "遺伝子1つの名前と取りうる範囲を表す" },
  "フィールド": { "name": "遺伝子の名前", "min": "下限", "max": "上限" },
  "処理": ["値を保持する"],
  "補足": ["ant_count は整数値として扱う"]
}
*/
struct GeneSpec {
    std::string_view name;
    double min;
    double max;
};

// 遺伝子の範囲表。値の範囲は仮の値で、実測後に決める (#324)。
inline constexpr std::array<GeneSpec, kGeneCount> kGeneSpecs{{
    {"movement_tendency", 0.0, 1.0},
    {"speed", 0.002, 0.05},
    {"acceleration", 0.0, 1.0},
    {"turning_response", 0.0, 1.0},
    {"sensor_angle", 0.1, 1.5},
    {"sensor_range", 0.02, 0.5},
    {"food_response", 0.0, 2.0},
    {"pheromone_sensitivity", 0.0, 1.0},
    {"pheromone_deposit_rate", 0.0, 1.0},
    {"pheromone_type_preference", 0.0, 1.0},
    {"neighbor_attraction", -1.0, 1.0},
    {"obstacle_response", 0.0, 1.0},
    {"exploration_tendency", 0.0, 1.0},
    {"inertia", 0.0, 0.99},
    {"noise", 0.0, 1.0},
    {"memory_rate", 0.0, 1.0},
    {"decision_threshold", 0.0, 1.0},
    {"food_channel_gain_0", 0.0, 1.0},
    {"food_channel_gain_1", 0.0, 1.0},
    {"food_channel_gain_2", 0.0, 1.0},
    {"food_channel_gain_3", 0.0, 1.0},
    {"ant_count", 8.0, 256.0},
}};

/*
{
  "責務": { "Genome": "巣の遺伝子（数値の配列）を保持する。親子の遺伝と突然変異の単位" },
  "フィールド": { "values": "gene:: の添字の順に並んだ遺伝子の値" },
  "処理": ["値を保持する"],
  "補足": ["範囲の検査は validate_genome が行う", "巣全体を1つの遺伝子型として扱う（Colony Genetics）"]
}
*/
struct Genome {
    std::array<double, kGeneCount> values{};
};

// 責務: 範囲の中央の値をすべて持つ遺伝子を作る
// 戻り値: 既定の遺伝子（pure baseline の初期値として使う）
[[nodiscard]] Genome default_genome();

/*
{
  "責務": { "validate_genome": "遺伝子の値が範囲内で有限かを検査する" },
  "処理": ["各遺伝子が有限かを確かめる", "範囲内かを確かめる", "ant_count が整数かを確かめる"],
  "引数": { "genome": "検査する遺伝子" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "範囲外、非有限、または ant_count が整数でないとき" }
}
*/
void validate_genome(const Genome& genome);

/*
{
  "責務": { "to_behavior": "遺伝子を、アリの行動パラメータへ変換する" },
  "処理": ["遺伝子の添字と行動パラメータの項目を対応させる", "ant_count を整数に直す"],
  "引数": { "genome": "変換する遺伝子" },
  "戻り値": { "behavior": "アリ1匹の行動パラメータ" },
  "エラー": { "std::invalid_argument": "遺伝子が不正なとき（validate_genome による）" }
}
*/
[[nodiscard]] AntBehavior to_behavior(const Genome& genome);

/*
{
  "責務": { "canonical_genome_text": "遺伝子を、名前と値の正規形の文字列にする" },
  "処理": ["遺伝子の順に 名前=値 を並べる", "値は17桁の十進表記で書く"],
  "引数": { "genome": "変換する遺伝子" },
  "戻り値": { "text": "1行1遺伝子の正規形" },
  "補足": ["ハッシュ計算と保存の両方で同じ文字列を使う"]
}
*/
[[nodiscard]] std::string canonical_genome_text(const Genome& genome);

/*
{
  "責務": { "genome_hash": "遺伝子の正規形から、64bit FNV-1a のハッシュを16桁の16進で作る" },
  "処理": ["正規形の文字列を作る", "FNV-1a 64bit で畳み込む", "16桁の16進にする"],
  "引数": { "genome": "ハッシュを作る遺伝子" },
  "戻り値": { "hash": "16桁の16進文字列" },
  "補足": ["同じ遺伝子なら同じ値。系統の同一性の照合に使う"]
}
*/
[[nodiscard]] std::string genome_hash(const Genome& genome);

/*
{
  "責務": { "random_genome": "範囲内の一様乱数で初期の遺伝子を作る" },
  "処理": ["各遺伝子を範囲内で一様に決める", "ant_count を整数にする"],
  "引数": { "rng": "乱数源（呼び出しごとに消費される）" },
  "戻り値": { "genome": "検査済みの初期遺伝子" },
  "副作用": { "rng": "乱数の状態を進める" }
}
*/
[[nodiscard]] Genome random_genome(DeterministicRng& rng);

/*
{
  "責務": { "crossover_genomes": "2つの親から、遺伝子ごとに一様交叉で子を作る" },
  "処理": ["遺伝子ごとに、どちらの親から取るかを乱数で決める", "ant_count を整数にする"],
  "引数": { "first": "親1", "second": "親2", "rng": "乱数源" },
  "戻り値": { "genome": "子の遺伝子" },
  "副作用": { "rng": "乱数の状態を進める" }
}
*/
[[nodiscard]] Genome crossover_genomes(const Genome& first, const Genome& second, DeterministicRng& rng);

/*
{
  "責務": { "mutate_genome": "遺伝子の一部に、範囲に比例した突然変異を入れる" },
  "処理": ["各遺伝子を確率 rate で選ぶ", "選ばれた遺伝子に範囲の scale 倍の擾乱を加える", "範囲内へ収め、ant_count を整数にする"],
  "引数": { "genome": "元の遺伝子", "rng": "乱数源", "rate": "遺伝子ごとの突然変異の確率 [0,1]", "scale": "擾乱の大きさ（範囲に対する割合）" },
  "戻り値": { "genome": "突然変異後の遺伝子" },
  "エラー": { "std::invalid_argument": "rate か scale が範囲外のとき" },
  "副作用": { "rng": "乱数の状態を進める" },
  "補足": ["擾乱は3つの一様乱数の和で近似した正規分布に近い形にする"]
}
*/
[[nodiscard]] Genome mutate_genome(const Genome& genome, DeterministicRng& rng, double rate, double scale);

} // namespace kadoka::ant_colony
