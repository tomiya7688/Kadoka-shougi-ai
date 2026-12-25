#include "kadoka/meikizuna/ecosystem.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::meikizuna {

namespace {

/* {
  "責務": "[kArchetypes: 種ごとの固定の初期 Genome（#391 仮の値）。SpeciesId の順]"
} */
constexpr std::array<Genome, kSpeciesCount> kArchetypes{{
    // Attacker
    Genome{{0.5, 0.3, 0.4, 0.9, 0.2, 0.5, 0.5, 0.1, 0.8, 0.5}},
    // Defender
    Genome{{0.5, 0.9, 0.4, 0.1, 0.3, 0.4, 0.4, 0.1, 0.1, 0.6}},
    // Materialist
    Genome{{0.9, 0.5, 0.3, 0.4, 0.6, 0.3, 0.3, 0.1, 0.3, 0.5}},
    // Mobility
    Genome{{0.4, 0.4, 0.9, 0.3, 0.3, 0.3, 0.6, 0.2, 0.4, 0.4}},
    // KingHunter
    Genome{{0.3, 0.2, 0.5, 0.9, 0.2, 0.3, 0.4, 0.1, 0.9, 0.7}},
    // Simplifier
    Genome{{0.6, 0.6, 0.2, 0.2, 0.9, 0.4, 0.2, 0.1, 0.2, 0.3}},
    // Explorer
    Genome{{0.3, 0.3, 0.6, 0.5, 0.1, 0.5, 0.7, 0.8, 0.6, 0.5}},
}};

/* {
  "責務": "[next_random: 決定的な乱数（splitmix64）を1つ進めて返す。処理系に依らず再現するため標準の乱数分布は使わない]",
  "処理": "[1: 内部状態を加算する] [2: ビット混合して64bitの値を返す]",
  "引数": "[state: 乱数の内部状態（更新される）]",
  "戻り値": "[value: 64bitの乱数]",
  "副作用": "[state を更新する]",
  "エラー": "[なし]"
} */
std::uint64_t next_random(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* {
  "責務": "[next_unit: [0, 1) の一様乱数を返す]",
  "処理": "[1: 64bit の乱数の上位53bitを 2^-53 倍する]",
  "引数": "[state: 乱数の内部状態（更新される）]",
  "戻り値": "[value: [0, 1) の値]",
  "副作用": "[state を更新する]",
  "エラー": "[なし]"
} */
double next_unit(std::uint64_t& state) noexcept {
    return static_cast<double>(next_random(state) >> 11) * 0x1.0p-53;
}

/* {
  "責務": "[clamp_unit: 値を [0, 1] に収める]",
  "引数": "[value: 対象の値]",
  "戻り値": "[clamped: [0, 1] の値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double clamp_unit(double value) noexcept {
    return std::clamp(value, 0.0, 1.0);
}

/* {
  "責務": "[clamp_reward: 報酬や質を [-1, 1] に収める]",
  "引数": "[value: 対象の値]",
  "戻り値": "[clamped: [-1, 1] の値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double clamp_reward(double value) noexcept {
    return std::clamp(value, -1.0, 1.0);
}

/* {
  "責務": "[species_index: 種を配列の添字へ変換する]",
  "引数": "[species: 種]",
  "戻り値": "[index: 0 以上 kSpeciesCount 未満の添字]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::size_t species_index(SpeciesId species) noexcept {
    return static_cast<std::size_t>(species);
}

/* {
  "責務": "[mutate_one_trait: Genome の1形質を有界に揺らした複製を作る（1形質の突然変異）]",
  "処理": "[1: 形質の添字を乱数で1つ選ぶ] [2: [-step, step] の幅で揺らし [0, 1] に収める]",
  "引数": "[genome: 親の Genome] [step: 最大幅] [state: 乱数の内部状態（更新される）]",
  "戻り値": "[child: 子の Genome]",
  "副作用": "[state を更新する]",
  "エラー": "[なし]"
} */
Genome mutate_one_trait(const Genome& genome, double step, std::uint64_t& state) {
    Genome child = genome;
    const auto index = std::min(static_cast<std::size_t>(next_unit(state) * kGenomeSize), kGenomeSize - 1);
    const double delta = (2.0 * next_unit(state) - 1.0) * step;
    child.traits[index] = clamp_unit(child.traits[index] + delta);
    return child;
}

/* {
  "責務": "[genome_score: Genome と特徴量の内積で1手の採点を求める]",
  "処理": "[1: 形質ごとに形質の値と特徴量の積を足す]",
  "引数": "[genome: 個体の Genome] [features: 候補手の特徴量]",
  "戻り値": "[score: 採点値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double genome_score(const Genome& genome, const MoveFeatures& features) noexcept {
    double score = 0.0;
    for (std::size_t k = 0; k < kGenomeSize; ++k)
        score += genome.traits[k] * features.values[k];
    return score;
}

/* {
  "責務": "[count_species: 種ごとの個体数を数える]",
  "引数": "[population: 個体の一覧]",
  "戻り値": "[counts: 種の添字ごとの個体数]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::array<std::size_t, kSpeciesCount> count_species(std::span<const Organism> population) noexcept {
    std::array<std::size_t, kSpeciesCount> counts{};
    for (const auto& organism : population)
        ++counts[species_index(organism.species)];
    return counts;
}

/* {
  "責務": "[append_event: 出来事を記録する]",
  "引数": "[state: 生態系（events が更新される）] [kind: 出来事の種類] [organism: 対象の個体] [parent_id: 親の個体]",
  "戻り値": "[なし]",
  "副作用": "[state.events に1件追加する]",
  "エラー": "[なし]"
} */
void append_event(EcosystemState& state, LifeEventKind kind, const Organism& organism, std::uint64_t parent_id) {
    state.events.push_back(LifeEvent{kind, organism.id, parent_id, organism.species, state.turn});
}

/* {
  "責務": "[fnv_mix: 64bitの値を FNV-1a で1つずつ混ぜる]",
  "引数": "[hash: 現在の値] [value: 混ぜる値]",
  "戻り値": "[hash: 更新後の値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::uint64_t fnv_mix(std::uint64_t hash, std::uint64_t value) noexcept {
    for (int shift = 0; shift < 64; shift += 8) {
        hash ^= (value >> shift) & 0xFFU;
        hash *= 0x100000001B3ULL;
    }
    return hash;
}

} // namespace

/* {
  "責務": "[species_name: 種の機械名を返す]",
  "処理": "[1: 種ごとの固定の文字列を返す]",
  "引数": "[species: 種]",
  "戻り値": "[name: 機械名（静的な文字列）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::string_view species_name(SpeciesId species) noexcept {
    switch (species) {
    case SpeciesId::Attacker:
        return "ATTACKER";
    case SpeciesId::Defender:
        return "DEFENDER";
    case SpeciesId::Materialist:
        return "MATERIALIST";
    case SpeciesId::Mobility:
        return "MOBILITY";
    case SpeciesId::KingHunter:
        return "KING_HUNTER";
    case SpeciesId::Simplifier:
        return "SIMPLIFIER";
    case SpeciesId::Explorer:
        return "EXPLORER";
    }
    return "UNKNOWN";
}

/* {
  "責務": "[build_starter_state: 初期生態系を作る。固定の archetype と seed から決定的に個体を作る]",
  "処理": "[1: 種ごとに min_per_species 体を置く] [2: 残りを round-robin で archetype の突然変異体として補う] [3: 全体の複製を seed_bank に保存する]",
  "引数": "[manifest: 初期集団の版と設定] [config: 最低個体数の設定]",
  "戻り値": "[state: 初期の生態系（turn は 0）]",
  "副作用": "[なし]",
  "エラー": "[initial_size が 種数 × min_per_species より小さい時は、種の最低数を満たす個体数まで増やす]"
} */
EcosystemState build_starter_state(const InitialPopulationManifest& manifest, const EcoConfig& config) {
    EcosystemState state;
    state.rng_state = manifest.seed;
    const std::size_t minimum_total = kSpeciesCount * config.min_per_species;
    const std::size_t target = std::max(manifest.initial_size, minimum_total);

    // 種の最低数を先に置き、残りは種を巡回して補う。
    for (std::size_t index = 0; state.population.size() < target; ++index) {
        const auto species = static_cast<SpeciesId>(index % kSpeciesCount);
        Organism organism;
        organism.id = state.next_id++;
        organism.parent_id = organism.id;
        organism.species = species;
        organism.genome = kArchetypes[species_index(species)];
        if (index >= kSpeciesCount)
            organism.genome = mutate_one_trait(organism.genome, config.mutation_step, state.rng_state);
        organism.energy = config.birth_cost;
        state.population.push_back(organism);
    }
    state.seed_bank = state.population;
    return state;
}

/* {
  "責務": "[evaluate_candidates: 候補手を全個体で採点し、EcoVote で1手を選ぶ。状態を変えない（探索の枝の隔離）]",
  "処理": "[1: 個体ごとに候補手の採点 score = genome · features を求める] [2: 個体ごとの confidence と正規化した energy と多様性の重みを求める] [3: 基本評価がある時は下限を通る候補だけに絞る] [4: EcoVote の最大の候補を選ぶ（同点は添字の小さい方）]",
  "引数": "[state: 現在の生態系] [candidates: 候補手の特徴量（空なら選べない）] [base_scores: 候補手ごとの基本評価（空なら下限を使わない）] [config: 数値の設定]",
  "戻り値": "[decision: 選択の結果]",
  "副作用": "[なし]",
  "エラー": "[candidates が空、または base_scores の長さが candidates と違う時は std::invalid_argument]"
} */
EcoDecision evaluate_candidates(const EcosystemState& state, std::span<const MoveFeatures> candidates,
                                std::span<const double> base_scores, const EcoConfig& config) {
    if (candidates.empty())
        throw std::invalid_argument("candidates must not be empty");
    if (!base_scores.empty() && base_scores.size() != candidates.size())
        throw std::invalid_argument("base_scores size must match candidates");

    const std::size_t move_count = candidates.size();
    const auto& population = state.population;
    const auto counts = count_species(population);

    EcoDecision decision;
    decision.eco_votes.assign(move_count, 0.0);

    double total_energy = 0.0;
    for (const auto& organism : population)
        total_energy += std::max(0.0, organism.energy);

    for (const auto& organism : population) {
        // 個体の候補手ごとの採点。散らばりが大きいほど自信が高い。
        std::vector<double> scores(move_count);
        double best = -std::numeric_limits<double>::infinity();
        double worst = std::numeric_limits<double>::infinity();
        std::size_t proposal = 0;
        for (std::size_t c = 0; c < move_count; ++c) {
            scores[c] = genome_score(organism.genome, candidates[c]);
            if (scores[c] > best) {
                best = scores[c];
                proposal = c;
            }
            worst = std::min(worst, scores[c]);
        }
        decision.proposals.push_back(proposal);

        const double spread = best - worst;
        const double confidence = spread / (spread + config.confidence_scale);
        const double normalized_energy = total_energy > 0.0 ? std::max(0.0, organism.energy) / total_energy
                                                            : 1.0 / static_cast<double>(population.size());
        const double share =
            static_cast<double>(counts[species_index(organism.species)]) / static_cast<double>(population.size());
        const double diversity_weight =
            std::max(config.min_diversity_weight,
                     1.0 / (1.0 + config.density_penalty * share * static_cast<double>(kSpeciesCount)));

        const double weight = confidence * normalized_energy * diversity_weight;
        for (std::size_t c = 0; c < move_count; ++c)
            decision.eco_votes[c] += scores[c] * weight;
    }

    // 基本評価の下限を通る候補だけを選択の対象にする。基本評価が無ければ全候補が対象。
    decision.safe_candidates.clear();
    if (base_scores.empty()) {
        for (std::size_t c = 0; c < move_count; ++c)
            decision.safe_candidates.push_back(c);
    } else {
        const double best_base = *std::max_element(base_scores.begin(), base_scores.end());
        for (std::size_t c = 0; c < move_count; ++c) {
            if (base_scores[c] >= best_base - config.base_floor_epsilon)
                decision.safe_candidates.push_back(c);
        }
    }

    decision.selected_index = decision.safe_candidates.front();
    for (const std::size_t c : decision.safe_candidates) {
        if (decision.eco_votes[c] > decision.eco_votes[decision.selected_index])
            decision.selected_index = c;
    }
    return decision;
}

/* {
  "責務": "[commit_transition: 実際に指された手の後だけ、食料・代謝・死亡・繁殖・突然変異・個体数の上限を反映する]",
  "処理": "[1: 各個体の提案の質を候補集合の平均との差で求め、選ばれた手に一致した個体には結果の差を加える] [2: energy を食料と代謝で更新し age を増やす] [3: 死亡（energy 以下、寿命、保護されない種の低い fitness）] [4: energy が閾値以上の個体は繁殖し、子は1形質だけ突然変異する] [5: 上限を超えたら fitness_ema の低い個体から取り除く] [6: 全滅なら種子銀行から復元する]",
  "引数": "[state: 更新する生態系] [candidates: 思考時と同じ候補手の特徴量] [decision: evaluate_candidates の結果] [outcome_delta: 実着手の結果の差（-1〜1に丸める。遅延 TD 信号）] [config: 数値の設定]",
  "戻り値": "[なし]",
  "副作用": "[state.population・state.events・state.turn・state.next_id・state.rng_state を更新する]",
  "エラー": "[decision.selected_index が候補の範囲外、または decision と個体数が合わない時は std::invalid_argument]"
} */
void commit_transition(EcosystemState& state, std::span<const MoveFeatures> candidates, const EcoDecision& decision,
                       double outcome_delta, const EcoConfig& config) {
    if (decision.selected_index >= candidates.size())
        throw std::invalid_argument("selected_index is out of range");
    if (decision.proposals.size() != state.population.size())
        throw std::invalid_argument("decision does not match the population");

    const double outcome = clamp_reward(outcome_delta);
    const std::size_t move_count = candidates.size();
    state.events.clear();

    // 1〜2: 提案の質と結果から報酬を作り、食料・代謝・fitness を更新する。
    for (std::size_t i = 0; i < state.population.size(); ++i) {
        auto& organism = state.population[i];
        double mean = 0.0;
        for (std::size_t c = 0; c < move_count; ++c)
            mean += genome_score(organism.genome, candidates[c]);
        mean /= static_cast<double>(move_count);
        const double quality = clamp_reward(genome_score(organism.genome, candidates[decision.proposals[i]]) - mean);

        const bool agreed = decision.proposals[i] == decision.selected_index;
        const double reward = quality + (agreed ? outcome : 0.0);
        organism.fitness_ema = (1.0 - config.fitness_alpha) * organism.fitness_ema + config.fitness_alpha * reward;
        organism.energy += config.food_scale * std::max(0.0, reward) - config.metabolism;
        organism.age += 1;
    }
    state.turn += 1;

    // 3: 死亡。energy が尽きた個体は必ず死ぬ。fitness と寿命による死亡は、種の最低数を守る。
    std::array<std::size_t, kSpeciesCount> remaining = count_species(state.population);
    std::vector<Organism> survivors;
    survivors.reserve(state.population.size());
    for (const auto& organism : state.population) {
        const std::size_t species = species_index(organism.species);
        const bool energy_dead = organism.energy <= 0.0;
        const bool aged_out = organism.age >= config.max_age;
        const bool poor =
            organism.age >= config.min_age_for_fitness_death && organism.fitness_ema < config.poor_fitness;
        const bool protected_species = remaining[species] <= config.min_per_species;
        if (energy_dead || ((aged_out || poor) && !protected_species)) {
            remaining[species] -= 1;
            append_event(state, LifeEventKind::Death, organism, organism.parent_id);
            continue;
        }
        survivors.push_back(organism);
    }

    // 4: 繁殖。新しく生まれた個体は、この手では繁殖しない。
    const std::size_t parents = survivors.size();
    for (std::size_t i = 0; i < parents; ++i) {
        auto& parent = survivors[i];
        if (parent.energy < config.birth_threshold)
            continue;
        Organism child;
        child.id = state.next_id++;
        child.parent_id = parent.id;
        child.species = parent.species;
        child.genome = mutate_one_trait(parent.genome, config.mutation_step, state.rng_state);
        child.energy = config.birth_cost;
        parent.energy -= config.birth_cost;
        append_event(state, LifeEventKind::Birth, child, parent.id);
        survivors.push_back(child);
    }

    // 5: 上限。種の最低数を満たす種から、fitness_ema の低い個体（同点は id の小さい方を残す）を取り除く。
    while (survivors.size() > config.population_cap) {
        const auto counts = count_species(survivors);
        std::size_t victim = survivors.size();
        for (std::size_t i = 0; i < survivors.size(); ++i) {
            if (counts[species_index(survivors[i].species)] <= config.min_per_species)
                continue;
            if (victim == survivors.size() || survivors[i].fitness_ema < survivors[victim].fitness_ema ||
                (survivors[i].fitness_ema == survivors[victim].fitness_ema && survivors[i].id < survivors[victim].id))
                victim = i;
        }
        if (victim == survivors.size()) {
            // 全ての種が最低数以下の時は、最も低い個体を取り除く。
            victim = 0;
            for (std::size_t i = 1; i < survivors.size(); ++i) {
                if (survivors[i].fitness_ema < survivors[victim].fitness_ema)
                    victim = i;
            }
        }
        append_event(state, LifeEventKind::Death, survivors[victim], survivors[victim].parent_id);
        survivors.erase(survivors.begin() + static_cast<std::ptrdiff_t>(victim));
    }

    // 6: 全滅した時は、種子銀行の複製を新しい id で復元する。
    if (survivors.empty() && !state.seed_bank.empty()) {
        for (const auto& seed : state.seed_bank) {
            Organism restored = seed;
            restored.parent_id = seed.id;
            restored.id = state.next_id++;
            restored.energy = config.birth_cost;
            restored.fitness_ema = 0.0;
            restored.age = 0;
            append_event(state, LifeEventKind::Restore, restored, seed.id);
            survivors.push_back(restored);
        }
    }

    state.population = std::move(survivors);
}

/* {
  "責務": "[compute_biodiversity: 個体の一覧から多様性の指標を求める]",
  "処理": "[1: 種ごとの個体数と占有率を数える] [2: richness・shannon・dominance を求める] [3: 形質ごとの標準偏差の平均を genome_diversity とする] [4: dominance が閾値以上なら単一種崩壊とする]",
  "引数": "[state: 生態系] [config: 単一種崩壊の閾値を含む設定]",
  "戻り値": "[metrics: 多様性の指標（個体がいなければ extinct_species だけ種の数、他は0）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
BiodiversityMetrics compute_biodiversity(const EcosystemState& state, const EcoConfig& config) {
    BiodiversityMetrics metrics;
    const auto& population = state.population;
    if (population.empty()) {
        metrics.extinct_species = kSpeciesCount;
        return metrics;
    }

    const auto counts = count_species(population);
    const double total = static_cast<double>(population.size());
    for (const std::size_t count : counts) {
        if (count == 0) {
            metrics.extinct_species += 1;
            continue;
        }
        metrics.richness += 1;
        const double share = static_cast<double>(count) / total;
        metrics.shannon -= share * std::log(share);
        metrics.dominance = std::max(metrics.dominance, share);
    }

    // 形質ごとの標準偏差の平均を、遺伝子の多様性とする。
    double deviation_sum = 0.0;
    for (std::size_t k = 0; k < kGenomeSize; ++k) {
        double mean = 0.0;
        for (const auto& organism : population)
            mean += organism.genome.traits[k];
        mean /= total;
        double variance = 0.0;
        for (const auto& organism : population) {
            const double diff = organism.genome.traits[k] - mean;
            variance += diff * diff;
        }
        deviation_sum += std::sqrt(variance / total);
    }
    metrics.genome_diversity = deviation_sum / static_cast<double>(kGenomeSize);
    metrics.monoculture_collapse = metrics.dominance >= config.dominance_collapse;
    return metrics;
}

/* {
  "責務": "[state_fingerprint: 生態系の内容を64bitの値にまとめる。同じ seed と同じ入力の再現を確かめる]",
  "処理": "[1: 個体の id・親・種・形質・energy・fitness_ema・age を順に FNV-1a で混ぜる] [2: 手番と乱数の内部状態を混ぜる]",
  "引数": "[state: 生態系]",
  "戻り値": "[fingerprint: 内容の要約値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::uint64_t state_fingerprint(const EcosystemState& state) noexcept {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    hash = fnv_mix(hash, state.turn);
    hash = fnv_mix(hash, state.rng_state);
    hash = fnv_mix(hash, state.next_id);
    for (const auto& organism : state.population) {
        hash = fnv_mix(hash, organism.id);
        hash = fnv_mix(hash, organism.parent_id);
        hash = fnv_mix(hash, static_cast<std::uint64_t>(organism.species));
        for (const double trait : organism.genome.traits)
            hash = fnv_mix(hash, std::bit_cast<std::uint64_t>(trait));
        hash = fnv_mix(hash, std::bit_cast<std::uint64_t>(organism.energy));
        hash = fnv_mix(hash, std::bit_cast<std::uint64_t>(organism.fitness_ema));
        hash = fnv_mix(hash, static_cast<std::uint64_t>(organism.age));
    }
    return hash;
}

} // namespace kadoka::meikizuna
