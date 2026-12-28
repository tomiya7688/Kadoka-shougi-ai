#include "kadoka/kizuna/kizuna.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::kizuna {
namespace {

/*
{
  "責務": { "kInitialJitter": "初期個体の特性に乗せる一様なずれの幅" },
  "補足": ["#391 仮の値。実測後に調整する"]
}
*/
constexpr double kInitialJitter = 0.1; // #391 仮の値

/*
{
  "責務": { "kNone": "見つからなかった添字を表す" }
}
*/
constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

/*
{
  "責務": { "kFnvOffset": "FNV-1a の初期値" }
}
*/
constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;

/*
{
  "責務": { "kFnvPrime": "FNV-1a の素数" }
}
*/
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

/*
{
  "責務": { "clamp_value": "値を [lo, hi] の範囲に収める" },
  "引数": {
    "v": "対象の値",
    "lo": "下限",
    "hi": "上限"
  },
  "戻り値": { "value": "収めた値" }
}
*/
double clamp_value(double v, double lo, double hi) {
    return std::min(hi, std::max(lo, v));
}

/*
{
  "責務": { "clamp01": "値を [0, 1] の範囲に収める" },
  "引数": { "v": "対象の値" },
  "戻り値": { "value": "収めた値" }
}
*/
double clamp01(double v) {
    return clamp_value(v, 0.0, 1.0);
}

/*
{
  "責務": { "hash_u64": "64bit の値を FNV-1a の状態に8バイトずつ混ぜる" },
  "引数": {
    "h": "ハッシュの状態（更新される）",
    "value": "混ぜる値"
  }
}
*/
void hash_u64(std::uint64_t& h, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        h ^= (value >> shift) & 0xFFU;
        h *= kFnvPrime;
    }
}

/*
{
  "責務": { "double_bits": "double の bit 表現を返す（ハッシュ用）" },
  "引数": { "v": "対象の値" },
  "戻り値": { "bits": "64bit の表現" }
}
*/
std::uint64_t double_bits(double v) {
    return std::bit_cast<std::uint64_t>(v);
}

/*
{
  "責務": { "species_index": "種を配列の添字に変換する" },
  "引数": { "species": "対象の種" },
  "戻り値": { "index": "添字" }
}
*/
std::size_t species_index(Species species) {
    return static_cast<std::size_t>(species);
}

/*
{
  "責務": { "trait_weight": "特性の値 [0, 1] を重み [-1, 1] に変換する" },
  "引数": { "g": "特性の値" },
  "戻り値": { "weight": "2g - 1" }
}
*/
double trait_weight(double g) {
    return 2.0 * g - 1.0;
}

/*
{
  "責務": { "noise_unit": "seed・個体・手番・候補から決定的な雑音 [-1, 1] を作る（乱数の状態を変えない）" },
  "処理": [
    "1: 4つの値を定数で混ぜて新しい seed を作る",
    "2: その seed で1回だけ乱数を引く"
  ],
  "引数": {
    "seed": "集団の seed",
    "id": "個体の番号",
    "turn": "手番",
    "candidate": "候補の番号"
  },
  "戻り値": { "noise": "[-1, 1] の雑音" }
}
*/
double noise_unit(std::uint64_t seed, std::uint64_t id, int turn, std::size_t candidate) {
    SplitMix64 r(seed ^ (id * 0x9E3779B97F4A7C15ULL) ^ (static_cast<std::uint64_t>(turn) * 0xC2B2AE3D27D4EB4FULL) ^
                 (static_cast<std::uint64_t>(candidate) * 0x165667B19E3779F9ULL));
    return r.uniform_signed();
}

/*
{
  "責務": { "pair_count": "k 個の要素の対の数を返す" },
  "引数": { "k": "要素の数" },
  "戻り値": { "pairs": "k(k-1)/2（k < 2 なら 0）" }
}
*/
std::size_t pair_count(std::size_t k) {
    return k >= 2 ? k * (k - 1) / 2 : 0;
}

} // namespace

/*
{
  "責務": { "species_name": "種の英字の固定名を返す" },
  "処理": ["1: 種ごとの固定名を返す"],
  "引数": { "species": "対象の種" },
  "戻り値": { "name": "ATTACKER などの固定名" }
}
*/
std::string species_name(Species species) {
    switch (species) {
    case Species::Attacker:
        return "ATTACKER";
    case Species::Defender:
        return "DEFENDER";
    case Species::Materialist:
        return "MATERIALIST";
    case Species::Mobility:
        return "MOBILITY";
    case Species::KingHunter:
        return "KING_HUNTER";
    case Species::Simplifier:
        return "SIMPLIFIER";
    case Species::Explorer:
        return "EXPLORER";
    }
    return "UNKNOWN";
}

/*
{
  "責務": { "official_v0_config": "公式 v0 の調整値（安全候補の床あり、集団の上限 64）を返す" },
  "戻り値": { "config": "公式 v0 の EcoConfig" }
}
*/
EcoConfig official_v0_config() {
    return EcoConfig{};
}

/*
{
  "責務": { "pure_ecovote_v1_config": "pure_ecovote_v1 の調整値（安全候補の床なし、集団の上限 8）を返す" },
  "処理": ["1: 公式 v0 の値から、床を無効にし集団の上限を 8 にする"],
  "戻り値": { "config": "pure_ecovote_v1 の EcoConfig" }
}
*/
EcoConfig pure_ecovote_v1_config() {
    EcoConfig config{};
    config.use_safe_floor = false;
    config.population_cap = 8;
    return config;
}

/*
{
  "責務": { "pure_population_base": "集団系 Pure の共通の土台（床・突然変異・密度罰なし、上限 8）を返す" },
  "戻り値": { "config": "土台の EcoConfig" }
}
*/
static EcoConfig pure_population_base() {
    EcoConfig config = pure_ecovote_v1_config();
    config.mutation_rate = 0.0;
    config.density_penalty = 0.0;
    return config;
}

/*
{
  "責務": { "pure_birth_death_population_v1_config": "繁殖と死だけの Pure の調整値を返す" },
  "戻り値": { "config": "土台そのままの EcoConfig" }
}
*/
EcoConfig pure_birth_death_population_v1_config() {
    return pure_population_base();
}

/*
{
  "責務": { "pure_mutation_population_v1_config": "子が必ず突然変異する Pure の調整値を返す" },
  "戻り値": { "config": "mutation_rate を 1 にした EcoConfig" }
}
*/
EcoConfig pure_mutation_population_v1_config() {
    EcoConfig config = pure_population_base();
    config.mutation_rate = 1.0;
    return config;
}

/*
{
  "責務": { "pure_niche_selection_v1_config": "niche 適応を使う Pure の調整値を返す" },
  "戻り値": { "config": "niche_strength を有効にした EcoConfig" }
}
*/
EcoConfig pure_niche_selection_v1_config() {
    EcoConfig config = pure_population_base();
    config.niche_strength = 1.0; // #391 仮の値
    return config;
}

/*
{
  "責務": { "pure_density_competition_v1_config": "密度罰を使う Pure の調整値を返す" },
  "戻り値": { "config": "density_penalty を公式の値にした EcoConfig" }
}
*/
EcoConfig pure_density_competition_v1_config() {
    EcoConfig config = pure_population_base();
    config.density_penalty = EcoConfig{}.density_penalty;
    return config;
}

/*
{
  "責務": { "pure_symbiosis_credit_v1_config": "共生の energy を使う Pure の調整値を返す" },
  "戻り値": { "config": "symbiosis_bonus を有効にした EcoConfig" }
}
*/
EcoConfig pure_symbiosis_credit_v1_config() {
    EcoConfig config = pure_population_base();
    config.symbiosis_bonus = 0.1; // #391 仮の値
    return config;
}

/*
{
  "責務": { "niche_affinity": "局面と種の得意分野の合い方を [0, 1] で返す" },
  "処理": ["1: 特徴量の絶対値の平均を求める", "2: 種の基準の特性が 0.5 を超える軸を重みにした加重平均を返す"],
  "引数": {
    "species": "対象の種",
    "candidates": "局面の候補手"
  },
  "戻り値": { "affinity": "[0, 1]" }
}
*/
double niche_affinity(Species species, const std::vector<CandidateFeatures>& candidates) {
    if (candidates.empty()) {
        return 0.0;
    }
    const Genome genome = archetype_genome(species);
    double weighted = 0.0;
    double total = 0.0;
    for (std::size_t f = 0; f < kFeatureCount; ++f) {
        const std::size_t trait =
            f == static_cast<std::size_t>(Feature::Danger) ? static_cast<std::size_t>(Trait::Risk) : f;
        const double weight = std::max(0.0, trait_weight(genome.traits[trait]));
        double activity = 0.0;
        for (const auto& c : candidates) {
            activity += std::abs(c.features[f]);
        }
        weighted += weight * clamp01(activity / static_cast<double>(candidates.size()));
        total += weight;
    }
    return total > 0.0 ? weighted / total : 0.0;
}

/*
{
  "責務": { "SplitMix64": "seed から乱数の状態を作る" },
  "引数": { "seed": "初期の seed" }
}
*/
SplitMix64::SplitMix64(std::uint64_t seed) : state_(seed) {}

/*
{
  "責務": { "next_u64": "次の 64bit の値を返し、状態を進める（SplitMix64）" },
  "処理": ["1: 状態に定数を足す", "2: 3段の混ぜ合わせで出力を作る"],
  "戻り値": { "value": "一様な 64bit の値" }
}
*/
std::uint64_t SplitMix64::next_u64() {
    state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

/*
{
  "責務": { "uniform01": "[0, 1) の一様な実数を返す（上位 53bit を使う。移植性のため標準の分布を使わない）" },
  "戻り値": { "value": "[0, 1) の値" }
}
*/
double SplitMix64::uniform01() {
    return static_cast<double>(next_u64() >> 11U) * (1.0 / 9007199254740992.0);
}

/*
{
  "責務": { "uniform_signed": "[-1, 1) の一様な実数を返す" },
  "戻り値": { "value": "[-1, 1) の値" }
}
*/
double SplitMix64::uniform_signed() {
    return 2.0 * uniform01() - 1.0;
}

/*
{
  "責務": { "state": "乱数の現在の状態を返す" },
  "戻り値": { "state": "内部の 64bit の状態" }
}
*/
std::uint64_t SplitMix64::state() const {
    return state_;
}

/*
{
  "責務": { "genome_score": "1個体の特性と1候補の特徴量から、採点を求める（純粋関数）" },
  "処理": [
    "1: 特性 0 から 6 の重み（2g - 1）と、同じ添字の特徴量を掛けて足す",
    "2: 危険（Danger）の特徴量に、2 * Risk - 1 を掛けて足す（Risk が高いほど危険を好み、低いほど避ける）",
    "3: 0.5 * Randomness * noise を足す"
  ],
  "引数": {
    "genome": "個体の特性",
    "candidate": "候補の特徴量",
    "noise_unit": "[-1, 1] の決定的な雑音"
  },
  "戻り値": { "score": "採点値" }
}
*/
double genome_score(const Genome& genome, const CandidateFeatures& candidate, double noise_unit) {
    const std::size_t danger = static_cast<std::size_t>(Feature::Danger);
    double score = 0.0;
    for (std::size_t f = 0; f < danger; ++f) {
        score += trait_weight(genome.traits[f]) * candidate.features[f];
    }
    const std::size_t risk = static_cast<std::size_t>(Trait::Risk);
    const std::size_t randomness = static_cast<std::size_t>(Trait::Randomness);
    score += trait_weight(genome.traits[risk]) * candidate.features[danger];
    score += 0.5 * genome.traits[randomness] * noise_unit;
    return score;
}

/*
{
  "責務": { "mutate_genome": "特性を1つか2つ、±strength の範囲で動かした新しい Genome を返す" },
  "処理": [
    "1: 乱数で動かす特性の数（1 か 2）を決める",
    "2: 特性の添字を乱数で選び、一様な幅で動かす",
    "3: 0 から 1 に収める"
  ],
  "引数": {
    "genome": "元の特性",
    "rng": "乱数（状態が進む）",
    "strength": "突然変異の幅"
  },
  "戻り値": { "genome": "突然変異後の特性" }
}
*/
Genome mutate_genome(const Genome& genome, SplitMix64& rng, double strength) {
    Genome out = genome;
    const int count = rng.uniform01() < 0.5 ? 1 : 2;
    for (int i = 0; i < count; ++i) {
        const auto index =
            std::min(kTraitCount - 1, static_cast<std::size_t>(rng.uniform01() * static_cast<double>(kTraitCount)));
        out.traits[index] = clamp01(out.traits[index] + rng.uniform_signed() * strength);
    }
    return out;
}

/*
{
  "責務": { "archetype_genome": "種の基準の特性を返す（既定 0.5 に、種ごとの値を重ねる）" },
  "処理": ["1: 全特性を 0.5 にする", "2: 種ごとに重ねる値を設定する"],
  "引数": { "species": "対象の種" },
  "戻り値": { "genome": "基準の特性" }
}
*/
Genome archetype_genome(Species species) {
    Genome g{};
    g.traits.fill(0.5);
    const auto put = [&g](Trait t, double v) { g.traits[static_cast<std::size_t>(t)] = v; };
    switch (species) {
    case Species::Attacker:
        put(Trait::Aggression, 0.8);
        put(Trait::Risk, 0.7);
        put(Trait::KingSafety, 0.4);
        put(Trait::Promotion, 0.6);
        break;
    case Species::Defender:
        put(Trait::KingSafety, 0.8);
        put(Trait::Aggression, 0.2);
        put(Trait::Risk, 0.2);
        break;
    case Species::Materialist:
        put(Trait::Material, 0.9);
        put(Trait::Simplification, 0.6);
        put(Trait::Risk, 0.4);
        break;
    case Species::Mobility:
        put(Trait::Mobility, 0.9);
        put(Trait::Center, 0.6);
        break;
    case Species::KingHunter:
        put(Trait::Aggression, 0.9);
        put(Trait::Risk, 0.8);
        put(Trait::KingSafety, 0.2);
        break;
    case Species::Simplifier:
        put(Trait::Simplification, 0.9);
        put(Trait::Material, 0.6);
        break;
    case Species::Explorer:
        put(Trait::Randomness, 0.8);
        put(Trait::Center, 0.4);
        break;
    }
    return g;
}

/*
{
  "責務": { "compute_metrics": "個体の列から多様性の指標を計算する（純粋関数）" },
  "処理": [
    "1: 種ごとの個体数を数え、richness・shannon・dominance を求める",
    "2: 個体の対の Euclid 距離の平均を sqrt(kTraitCount) で割る（個体が2未満なら 0）"
  ],
  "引数": { "organisms": "対象の個体の列" },
  "戻り値": { "metrics": "多様性の指標（空なら全て 0）" }
}
*/
BiodiversityMetrics compute_metrics(const std::vector<Organism>& organisms) {
    BiodiversityMetrics m{};
    if (organisms.empty()) {
        return m;
    }
    std::array<std::size_t, kSpeciesCount> counts{};
    for (const auto& o : organisms) {
        ++counts[species_index(o.species)];
    }
    const double n = static_cast<double>(organisms.size());
    std::size_t max_count = 0;
    for (std::size_t c : counts) {
        if (c > 0) {
            ++m.richness;
            const double p = static_cast<double>(c) / n;
            m.shannon -= p * std::log(p);
        }
        max_count = std::max(max_count, c);
    }
    m.dominance = static_cast<double>(max_count) / n;
    if (organisms.size() >= 2) {
        double sum = 0.0;
        std::size_t pairs = 0;
        for (std::size_t i = 0; i < organisms.size(); ++i) {
            for (std::size_t j = i + 1; j < organisms.size(); ++j) {
                double d2 = 0.0;
                for (std::size_t t = 0; t < kTraitCount; ++t) {
                    const double diff = organisms[i].genome.traits[t] - organisms[j].genome.traits[t];
                    d2 += diff * diff;
                }
                sum += std::sqrt(d2);
                ++pairs;
            }
        }
        m.genome_diversity = sum / static_cast<double>(pairs) / std::sqrt(static_cast<double>(kTraitCount));
    }
    return m;
}

/*
{
  "責務": { "EcosystemState": "manifest と config から初期の生態系を作る" },
  "処理": [
    "1: manifest と config を検査する",
    "2: 種の最低個体数を並べ、残りを種の順に回して埋める",
    "3: 各個体の特性は種の基準に小さなずれを乗せる",
    "4: 同じ初期集団の写しを緊急の種子バンクとして保存する"
  ],
  "引数": {
    "manifest": "初期集団の定義",
    "config": "調整値"
  },
  "エラー": {
    "std::invalid_argument": "集団の大きさが0か上限超え、最低個体数の合計超え、birth_cost が birth_threshold 以上、尺度が0以下、niche_strength か symbiosis_bonus が負のとき"
  }
}
*/
EcosystemState::EcosystemState(const InitialPopulationManifest& manifest, const EcoConfig& config)
    : manifest_(manifest), config_(config), rng_(manifest.seed) {
    if (manifest.population_size == 0 || manifest.population_size > config.population_cap) {
        throw std::invalid_argument("初期集団の大きさが範囲外です");
    }
    std::size_t minimum_total = 0;
    for (std::size_t c : manifest.species_minimum) {
        minimum_total += c;
    }
    if (minimum_total > manifest.population_size) {
        throw std::invalid_argument("種の最低個体数の合計が集団の大きさを超えています");
    }
    if (!(config.birth_cost < config.birth_threshold)) {
        throw std::invalid_argument("birth_cost は birth_threshold 未満である必要があります");
    }
    if (!(config.quality_scale > 0.0) || !(config.td_scale > 0.0)) {
        throw std::invalid_argument("quality_scale と td_scale は正の値である必要があります");
    }

    if (!(config.niche_strength >= 0.0) || !(config.symbiosis_bonus >= 0.0)) {
        throw std::invalid_argument("niche_strength と symbiosis_bonus は 0 以上である必要があります");
    }

    std::vector<Species> plan;
    plan.reserve(manifest.population_size);
    for (std::size_t s = 0; s < kSpeciesCount; ++s) {
        for (std::size_t k = 0; k < manifest.species_minimum[s]; ++k) {
            plan.push_back(static_cast<Species>(s));
        }
    }
    std::size_t fill = 0;
    while (plan.size() < manifest.population_size) {
        plan.push_back(static_cast<Species>(fill % kSpeciesCount));
        ++fill;
    }

    organisms_.reserve(config.population_cap);
    for (Species s : plan) {
        Organism o;
        o.id = next_id_++;
        o.species = s;
        o.genome = archetype_genome(s);
        for (double& t : o.genome.traits) {
            t = clamp01(t + rng_.uniform_signed() * kInitialJitter);
        }
        o.energy = config.initial_energy;
        organisms_.push_back(o);
    }
    seed_bank_ = organisms_;
}

/*
{
  "責務": { "organisms": "現在の個体の列を返す" },
  "戻り値": { "organisms": "個体の列（番号の順）" }
}
*/
const std::vector<Organism>& EcosystemState::organisms() const {
    return organisms_;
}

/*
{
  "責務": { "turn": "確定した手番の数を返す" },
  "戻り値": { "turn": "手番" }
}
*/
int EcosystemState::turn() const {
    return turn_;
}

/*
{
  "責務": { "species_counts": "種ごとの現在の個体数を返す" },
  "戻り値": { "counts": "種の添字で引く個体数" }
}
*/
std::array<std::size_t, kSpeciesCount> EcosystemState::species_counts() const {
    std::array<std::size_t, kSpeciesCount> counts{};
    for (const auto& o : organisms_) {
        ++counts[species_index(o.species)];
    }
    return counts;
}

/*
{
  "責務": { "metrics": "現在の多様性の指標を返す" },
  "戻り値": { "metrics": "多様性の指標" }
}
*/
BiodiversityMetrics EcosystemState::metrics() const {
    return compute_metrics(organisms_);
}

/*
{
  "責務": { "state_hash": "乱数・手番・個体の全フィールドから FNV-1a のハッシュを作る" },
  "処理": ["1: 手番・次の番号・乱数の状態を混ぜる", "2: 個体ごとに、番号・種・特性・energy・適応度・年齢・親・生まれた手番を混ぜる"],
  "戻り値": { "hash": "64bit のハッシュ" }
}
*/
std::uint64_t EcosystemState::state_hash() const {
    std::uint64_t h = kFnvOffset;
    hash_u64(h, static_cast<std::uint64_t>(turn_));
    hash_u64(h, next_id_);
    hash_u64(h, rng_.state());
    hash_u64(h, organisms_.size());
    for (const auto& o : organisms_) {
        hash_u64(h, o.id);
        hash_u64(h, species_index(o.species));
        for (double t : o.genome.traits) {
            hash_u64(h, double_bits(t));
        }
        hash_u64(h, double_bits(o.energy));
        hash_u64(h, double_bits(o.fitness_ema));
        hash_u64(h, static_cast<std::uint64_t>(o.age));
        hash_u64(h, o.parent_id.has_value() ? *o.parent_id + 1 : 0);
        hash_u64(h, static_cast<std::uint64_t>(o.born_turn));
    }
    return h;
}

/*
{
  "責務": { "events": "これまでの事象の記録を返す" },
  "戻り値": { "events": "事象の列（起きた順）" }
}
*/
const std::vector<EcoEvent>& EcosystemState::events() const {
    return events_;
}

/*
{
  "責務": { "lineage": "これまでの系譜の記録を返す" },
  "戻り値": { "lineage": "親から子への記録の列" }
}
*/
const std::vector<LineageRecord>& EcosystemState::lineage() const {
    return lineage_;
}

/*
{
  "責務": { "turn_records": "手番ごとの要約を返す" },
  "戻り値": { "records": "手番の要約の列" }
}
*/
const std::vector<TurnRecord>& EcosystemState::turn_records() const {
    return records_;
}

/*
{
  "責務": { "evaluate": "候補ごとの EcoVote を求め、安全候補の床の中で最大の候補を選ぶ。状態は変えない" },
  "処理": [
    "1: 候補の数と上限を確かめる",
    "2: 個体ごとに候補の採点を求め、提案・確信度・重み（energy と密度罰）を作って EcoVote に足す",
    "3: 床が有効なら BaseScore >= 最善 - epsilon の候補だけから、EcoVote の最大を選ぶ（同点は番号の小さい方）"
  ],
  "引数": { "candidates": "候補手の共有入力（候補の番号の順）" },
  "戻り値": { "decision": "評価の結果" },
  "エラー": {
    "std::invalid_argument": "候補が空、または max_candidates を超えるとき",
    "std::logic_error": "個体がいないとき"
  },
  "補足": ["同じ状態と同じ候補なら同じ結果になる（決定的）"]
}
*/
EcoDecision EcosystemState::evaluate(const std::vector<CandidateFeatures>& candidates) const {
    if (candidates.empty()) {
        throw std::invalid_argument("候補手が空です");
    }
    if (candidates.size() > config_.max_candidates) {
        throw std::invalid_argument("候補手が上限を超えています");
    }
    if (organisms_.empty()) {
        throw std::logic_error("個体がいません");
    }

    const std::size_t n = organisms_.size();
    const std::size_t m = candidates.size();
    const auto counts = species_counts();
    double total_energy = 0.0;
    for (const auto& o : organisms_) {
        total_energy += o.energy;
    }
    double best_base = -std::numeric_limits<double>::infinity();
    for (const auto& c : candidates) {
        best_base = std::max(best_base, c.base_score);
    }

    EcoDecision d;
    d.eco_vote.assign(m, 0.0);
    d.organism_ids.reserve(n);
    d.proposals.reserve(n);
    std::vector<double> scores(m, 0.0);
    std::array<double, kSpeciesCount> niche{};
    for (std::size_t s = 0; s < kSpeciesCount; ++s) {
        niche[s] = 1.0 + config_.niche_strength * niche_affinity(static_cast<Species>(s), candidates);
    }
    for (const auto& o : organisms_) {
        for (std::size_t j = 0; j < m; ++j) {
            scores[j] = genome_score(o.genome, candidates[j], noise_unit(manifest_.seed, o.id, turn_, j));
        }
        std::size_t proposal = 0;
        for (std::size_t j = 1; j < m; ++j) {
            if (scores[j] > scores[proposal]) {
                proposal = j;
            }
        }
        double second = -std::numeric_limits<double>::infinity();
        for (std::size_t j = 0; j < m; ++j) {
            if (j != proposal) {
                second = std::max(second, scores[j]);
            }
        }
        const double gap = (m == 1) ? 1.0 : scores[proposal] - second;
        const double confidence = 0.5 + 0.5 * gap / (gap + 1.0);
        const double norm_energy = total_energy > 0.0 ? o.energy / total_energy : 1.0 / static_cast<double>(n);
        const double density = static_cast<double>(counts[species_index(o.species)]) / static_cast<double>(n);
        const double diversity = 1.0 / (1.0 + config_.density_penalty * density);
        const double weight = confidence * norm_energy * diversity * niche[species_index(o.species)];
        for (std::size_t j = 0; j < m; ++j) {
            d.eco_vote[j] += scores[j] * weight;
        }
        d.organism_ids.push_back(o.id);
        d.proposals.push_back(proposal);
    }

    d.floor_applied = config_.use_safe_floor;
    bool found = false;
    for (std::size_t j = 0; j < m; ++j) {
        if (config_.use_safe_floor && candidates[j].base_score < best_base - config_.safe_epsilon) {
            continue;
        }
        if (!found || d.eco_vote[j] > d.eco_vote[d.selected_index]) {
            d.selected_index = j;
            found = true;
        }
    }
    return d;
}

/*
{
  "責務": { "commit_transition": "実際に指した後の手番を確定し、集団を更新する" },
  "処理": [
    "1: decision と candidates が同じ状態から作られたことを確かめる",
    "2: 個体ごとに、反事実の質と、支持個体には実際の手の結果を加えて適応度と energy を更新する（代謝を引く。niche の食料と共生の energy は設定が有効な時だけ）",
    "3: 死（energy 0 以下・寿命・適応度の低さ）。種の個体数が rare_species_floor 以下の死は起こさない",
    "4: 繁殖（energy が閾値以上の親を番号の順に）。上限なら適応度の最も低い個体（希少種を除く）を、親より低いときだけ置き換える",
    "5: 子の突然変異と、系譜・事象の記録。種が消えたら Extinction、集団が空なら種子バンクから復元する",
    "6: 単一種の占有が閾値以上なら EcoCollapse を記録し、手番の要約を残す"
  ],
  "引数": {
    "decision": "evaluate の結果（同じ状態から作ったもの）",
    "candidates": "evaluate に渡したのと同じ候補",
    "eval_delta": "実際の手を指した後の評価の変化（自分側の正の値が良い）"
  },
  "戻り値": { "record": "この手番の要約" },
  "エラー": {
    "std::invalid_argument": "候補の数と decision が合わない、または選択と提案の添字が範囲外のとき",
    "std::logic_error": "評価後に個体の集合が変わっているとき"
  }
}
*/
TurnRecord EcosystemState::commit_transition(const EcoDecision& decision,
                                             const std::vector<CandidateFeatures>& candidates, double eval_delta) {
    if (candidates.empty() || decision.eco_vote.size() != candidates.size() ||
        decision.selected_index >= candidates.size()) {
        throw std::invalid_argument("候補と判断が合いません");
    }
    if (decision.organism_ids.size() != organisms_.size() || decision.proposals.size() != organisms_.size()) {
        throw std::logic_error("評価後に個体の集合が変わりました");
    }
    for (std::size_t i = 0; i < organisms_.size(); ++i) {
        if (decision.organism_ids[i] != organisms_[i].id) {
            throw std::logic_error("評価後に個体の集合が変わりました");
        }
        if (decision.proposals[i] >= candidates.size()) {
            throw std::invalid_argument("提案の添字が範囲外です");
        }
    }

    const auto before_counts = species_counts();
    turn_ += 1;
    const int turn = turn_;

    double best_base = -std::numeric_limits<double>::infinity();
    for (const auto& c : candidates) {
        best_base = std::max(best_base, c.base_score);
    }
    const double td = clamp_value(eval_delta / config_.td_scale, -1.0, 1.0);

    // 1: 適応度・年齢・代謝を更新し、支持個体を数える（共生 telemetry 用）
    std::size_t supporters = 0;
    std::array<std::size_t, kSpeciesCount> supporters_by_species{};
    for (std::size_t i = 0; i < organisms_.size(); ++i) {
        Organism& o = organisms_[i];
        const std::size_t proposal = decision.proposals[i];
        const bool supporter = proposal == decision.selected_index;
        const double quality = candidates[proposal].base_score - best_base;
        const double closeness = 1.0 + clamp_value(quality / config_.quality_scale, -1.0, 0.0);
        const double td_i = supporter ? td : 0.0;
        const double signal = clamp_value((closeness - 0.5) + 0.5 * td_i, -1.0, 1.0);
        o.fitness_ema = (1.0 - config_.alpha) * o.fitness_ema + config_.alpha * signal;
        o.age += 1;
        // niche に合う種は、成功で得る食料が増える（失敗の減り方は変えない）
        const double niche_food =
            signal > 0.0 ? 1.0 + config_.niche_strength * niche_affinity(o.species, candidates) : 1.0;
        o.energy = clamp_value(o.energy + config_.food_rate * signal * niche_food - config_.metabolism, 0.0,
                               config_.energy_cap);
        if (supporter) {
            ++supporters;
            ++supporters_by_species[species_index(o.species)];
        }
    }

    // 共生: 異種が同じ手を支持して成功した時だけ、支持個体に energy を配る
    const auto supporter_species = static_cast<std::size_t>(
        std::count_if(supporters_by_species.begin(), supporters_by_species.end(), [](std::size_t c) { return c > 0; }));
    if (td > 0.0 && supporter_species >= 2) {
        for (std::size_t i = 0; i < organisms_.size(); ++i) {
            if (decision.proposals[i] == decision.selected_index) {
                organisms_[i].energy =
                    clamp_value(organisms_[i].energy + config_.symbiosis_bonus * td, 0.0, config_.energy_cap);
            }
        }
    }

    // 2: 死。希少種（個体数が rare_species_floor 以下）の死は起こさない
    std::size_t deaths = 0;
    auto live = species_counts();
    std::vector<bool> dead(organisms_.size(), false);
    for (std::size_t i = 0; i < organisms_.size(); ++i) {
        const Organism& o = organisms_[i];
        const std::size_t s = species_index(o.species);
        const bool doomed = o.energy <= 0.0 || o.age > config_.max_age ||
                            (o.age >= config_.grace && o.fitness_ema < config_.death_fitness);
        if (!doomed || live[s] <= config_.rare_species_floor) {
            continue;
        }
        dead[i] = true;
        --live[s];
        ++deaths;
        events_.push_back(EcoEvent{EcoEventKind::Death, turn, o.id, o.species});
    }
    std::vector<Organism> survivors;
    survivors.reserve(organisms_.size());
    for (std::size_t i = 0; i < organisms_.size(); ++i) {
        if (!dead[i]) {
            survivors.push_back(std::move(organisms_[i]));
        }
    }
    organisms_ = std::move(survivors);

    // 3: 繁殖と突然変異。上限なら適応度の低い個体と置き換える（同じ位置に書く）
    std::size_t births = 0;
    std::size_t mutations = 0;
    live = species_counts();
    const std::size_t parents = organisms_.size();
    for (std::size_t i = 0; i < parents; ++i) {
        if (organisms_[i].energy < config_.birth_threshold) {
            continue;
        }
        const Organism parent = organisms_[i];
        bool replacing = false;
        std::size_t victim = kNone;
        if (organisms_.size() >= config_.population_cap) {
            replacing = true;
            for (std::size_t j = 0; j < organisms_.size(); ++j) {
                if (live[species_index(organisms_[j].species)] <= config_.rare_species_floor) {
                    continue;
                }
                if (organisms_[j].fitness_ema >= parent.fitness_ema) {
                    continue;
                }
                if (victim == kNone || organisms_[j].fitness_ema < organisms_[victim].fitness_ema) {
                    victim = j;
                }
            }
            if (victim == kNone) {
                continue;
            }
        }

        organisms_[i].energy -= config_.birth_cost;
        Organism child;
        child.species = parent.species;
        child.genome = parent.genome;
        child.energy = config_.birth_cost;
        child.parent_id = parent.id;
        child.born_turn = turn;
        if (rng_.uniform01() < config_.mutation_rate) {
            child.genome = mutate_genome(parent.genome, rng_, config_.mutation_strength);
            ++mutations;
        }
        if (replacing) {
            const Organism& out = organisms_[victim];
            --live[species_index(out.species)];
            events_.push_back(EcoEvent{EcoEventKind::Death, turn, out.id, out.species});
            ++deaths;
        }
        child.id = next_id_++;
        ++live[species_index(child.species)];
        if (replacing) {
            organisms_[victim] = child;
        } else {
            organisms_.push_back(child);
        }
        if (child.genome.traits != parent.genome.traits) {
            events_.push_back(EcoEvent{EcoEventKind::Mutation, turn, child.id, child.species});
        }
        events_.push_back(EcoEvent{EcoEventKind::Birth, turn, child.id, child.species});
        lineage_.push_back(LineageRecord{parent.id, child.id, turn});
        ++births;
    }

    // 4: 種の消滅を記録し、集団が空なら種子バンクから復元する
    const auto after_counts = species_counts();
    for (std::size_t s = 0; s < kSpeciesCount; ++s) {
        if (before_counts[s] > 0 && after_counts[s] == 0) {
            events_.push_back(EcoEvent{EcoEventKind::Extinction, turn, 0, static_cast<Species>(s)});
        }
    }
    if (organisms_.empty()) {
        for (Organism o : seed_bank_) {
            o.id = next_id_++;
            o.parent_id.reset();
            o.born_turn = turn;
            organisms_.push_back(o);
            events_.push_back(EcoEvent{EcoEventKind::EmergencyRestore, turn, o.id, o.species});
        }
    }

    // 5: 指標・占有の記録と要約
    const BiodiversityMetrics metrics = compute_metrics(organisms_);
    const auto counts = species_counts();
    if (metrics.dominance >= config_.monoculture_threshold) {
        std::size_t dominant = 0;
        for (std::size_t s = 1; s < kSpeciesCount; ++s) {
            if (counts[s] > counts[dominant]) {
                dominant = s;
            }
        }
        events_.push_back(EcoEvent{EcoEventKind::EcoCollapse, turn, 0, static_cast<Species>(dominant)});
    }

    std::size_t symbiosis = pair_count(supporters);
    for (std::size_t s = 0; s < kSpeciesCount; ++s) {
        symbiosis -= pair_count(supporters_by_species[s]);
    }

    TurnRecord record;
    record.turn = turn;
    record.selected_index = decision.selected_index;
    record.population_size = organisms_.size();
    record.species_counts = counts;
    record.metrics = metrics;
    record.births = births;
    record.deaths = deaths;
    record.mutations = mutations;
    record.symbiosis_pairs = symbiosis;
    records_.push_back(record);
    return record;
}

} // namespace kadoka::kizuna
