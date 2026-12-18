#include "kadoka/ant_colony/genome.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace kadoka::ant_colony {

namespace {

// 責務: 値を範囲へ収める
double clamp_gene(double value, const GeneSpec& spec) {
    return std::max(spec.min, std::min(spec.max, value));
}

// 責務: ant_count を最も近い整数にして範囲へ収める
double round_ant_count(double value) {
    return clamp_gene(std::round(value), kGeneSpecs[gene::kAntCount]);
}

// 責務: 遺伝子の値を、範囲へ収めて ant_count を整数にする（生成・変換の後始末）
void normalize(Genome& genome) {
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        genome.values[i] = clamp_gene(genome.values[i], kGeneSpecs[i]);
    }
    genome.values[gene::kAntCount] = round_ant_count(genome.values[gene::kAntCount]);
}

} // namespace

Genome default_genome() {
    Genome genome{};
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        genome.values[i] = (kGeneSpecs[i].min + kGeneSpecs[i].max) / 2.0;
    }
    genome.values[gene::kAntCount] = round_ant_count(genome.values[gene::kAntCount]);
    return genome;
}

void validate_genome(const Genome& genome) {
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        const double value = genome.values[i];
        if (!std::isfinite(value) || value < kGeneSpecs[i].min || value > kGeneSpecs[i].max) {
            throw std::invalid_argument("遺伝子の値が範囲外か有限ではありません");
        }
    }
    const double count = genome.values[gene::kAntCount];
    if (std::floor(count) != count) {
        throw std::invalid_argument("ant_count は整数が必要です");
    }
}

AntBehavior to_behavior(const Genome& genome) {
    validate_genome(genome);
    const auto& v = genome.values;
    AntBehavior behavior{};
    behavior.movement_tendency = v[gene::kMovementTendency];
    behavior.speed = v[gene::kSpeed];
    behavior.acceleration = v[gene::kAcceleration];
    behavior.turning_response = v[gene::kTurningResponse];
    behavior.sensor_angle = v[gene::kSensorAngle];
    behavior.sensor_range = v[gene::kSensorRange];
    behavior.food_response = v[gene::kFoodResponse];
    behavior.pheromone_sensitivity = v[gene::kPheromoneSensitivity];
    behavior.pheromone_deposit_rate = v[gene::kPheromoneDepositRate];
    behavior.pheromone_type_preference = v[gene::kPheromoneTypePreference];
    behavior.neighbor_attraction = v[gene::kNeighborAttraction];
    behavior.obstacle_response = v[gene::kObstacleResponse];
    behavior.exploration_tendency = v[gene::kExplorationTendency];
    behavior.inertia = v[gene::kInertia];
    behavior.noise = v[gene::kNoise];
    behavior.memory_rate = v[gene::kMemoryRate];
    behavior.decision_threshold = v[gene::kDecisionThreshold];
    for (std::size_t k = 0; k < kFoodFeatureCount; ++k) {
        behavior.food_channel_gain[k] = v[gene::kFoodChannelGain0 + k];
    }
    behavior.ant_count = static_cast<std::size_t>(v[gene::kAntCount]);
    return behavior;
}

std::string canonical_genome_text(const Genome& genome) {
    std::string text;
    char buffer[64];
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        // 17桁は double を往復させるのに必要な桁数。
        std::snprintf(buffer, sizeof(buffer), "%.17g", genome.values[i]);
        text += std::string(kGeneSpecs[i].name);
        text += '=';
        text += buffer;
        text += '\n';
    }
    return text;
}

std::string genome_hash(const Genome& genome) {
    // FNV-1a 64bit。外部依存が無く、処理系に依存しない。
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char c : canonical_genome_text(genome)) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3ULL;
    }
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(16, '0');
    for (std::size_t i = 0; i < 16; ++i) {
        out[15 - i] = kDigits[(hash >> (4 * i)) & 0xFU];
    }
    return out;
}

Genome random_genome(DeterministicRng& rng) {
    Genome genome{};
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        const GeneSpec& spec = kGeneSpecs[i];
        genome.values[i] = spec.min + rng.next_unit() * (spec.max - spec.min);
    }
    normalize(genome);
    return genome;
}

Genome crossover_genomes(const Genome& first, const Genome& second, DeterministicRng& rng) {
    Genome child{};
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        // 遺伝子ごとに親を選ぶ。連鎖は考えない一様交叉。
        child.values[i] = rng.next_unit() < 0.5 ? first.values[i] : second.values[i];
    }
    normalize(child);
    return child;
}

Genome mutate_genome(const Genome& genome, DeterministicRng& rng, double rate, double scale) {
    if (!std::isfinite(rate) || rate < 0.0 || rate > 1.0) {
        throw std::invalid_argument("突然変異の確率は [0,1] が必要です");
    }
    if (!std::isfinite(scale) || scale < 0.0) {
        throw std::invalid_argument("突然変異の大きさは0以上が必要です");
    }
    Genome child = genome;
    for (std::size_t i = 0; i < kGeneCount; ++i) {
        if (rng.next_unit() >= rate) {
            continue;
        }
        // 3つの一様乱数の和は、中心が0の山形の分布になる。
        const double bell = rng.next_unit() + rng.next_unit() + rng.next_unit() - 1.5;
        const GeneSpec& spec = kGeneSpecs[i];
        child.values[i] += scale * (spec.max - spec.min) * bell;
    }
    normalize(child);
    return child;
}

} // namespace kadoka::ant_colony
