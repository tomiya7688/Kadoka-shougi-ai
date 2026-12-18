#include "kadoka/evaluation_program/optimizer.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::evaluation_program {

namespace {

// #319 仮の値: 初期集団1個体あたりの生成の試行の上限
constexpr std::size_t kInitialAttemptsPerMember = 64;

/*
{
  "責務": {"make_individual": "式から個体を作る（identity と正準テキストを付ける）"},
  "引数": {"root": "式", "library": "特徴量の表", "generation": "生まれた世代", "fitness": "適応度", "lineage": "系譜"},
  "戻り値": {"individual": "作った個体"},
  "副作用": {},
  "エラー": {},
  "補足": ["式が制約違反なら std::invalid_argument"]
}
*/
Individual make_individual(Node root, const FeatureLibrary& library, std::size_t generation, double fitness,
                           std::vector<Provenance> lineage) {
    Individual individual;
    individual.hash = program_hash(root, library);
    individual.canonical_text = to_canonical_text(root, library);
    individual.root = std::move(root);
    individual.generation = generation;
    individual.fitness = fitness;
    individual.lineage = std::move(lineage);
    return individual;
}

/*
{
  "責務": {"evaluate_node": "式の適応度を求め、罰則（節点数×係数）を引く"},
  "処理": ["計算回数を数える", "適応度を求める", "節点数に応じた罰則を引く"],
  "引数": {"root": "式", "fitness": "適応度の関数", "config": "罰則の係数を含む設定", "evaluations": "計算回数（参照で増やす）"},
  "戻り値": {"value": "罰則込みの適応度"},
  "副作用": {},
  "エラー": {},
  "補足": ["evaluations を増やす"]
}
*/
double evaluate_node(const Node& root, const FitnessFunction& fitness, const SearchConfig& config,
                     std::size_t& evaluations) {
    ++evaluations;
    return fitness(root) - config.complexity_penalty * static_cast<double>(node_count(root));
}

/*
{
  "責務": {"sort_by_fitness": "個体を適応度の高い順に並べる（同点は identity の辞書順）"},
  "引数": {"population": "並べ替える集団（参照で変わる）"},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": ["population の順序を変える"]
}
*/
void sort_by_fitness(std::vector<Individual>& population) {
    std::stable_sort(population.begin(), population.end(), [](const Individual& a, const Individual& b) {
        if (a.fitness != b.fitness)
            return a.fitness > b.fitness;
        return a.hash < b.hash;
    });
}

/*
{
  "責務": {"tournament": "2個体を乱数で選び、適応度の高い方を返す（集団は並べ替え済み）"},
  "引数": {"population": "並べ替え済みの集団", "rng": "乱数の生成器"},
  "戻り値": {"parent": "選んだ個体への参照"},
  "副作用": {},
  "エラー": {},
  "補足": ["rng の内部状態を進める"]
}
*/
const Individual& tournament(const std::vector<Individual>& population, SplitMix64& rng) {
    const auto a = static_cast<std::size_t>(rng.below(population.size()));
    const auto b = static_cast<std::size_t>(rng.below(population.size()));
    return population[std::min(a, b)];
}

/*
{
  "責務": {"summarize": "集団と世代の計数から世代の要約を作る"},
  "引数": {"generation": "世代番号", "population": "並べ替え済みの集団", "counts": "新規評価・重複・棄却の数"},
  "戻り値": {"record": "世代の要約"},
  "副作用": {},
  "エラー": {},
  "補足": ["なし（集団が空なら値は0）"]
}
*/
GenerationRecord summarize(std::size_t generation, const std::vector<Individual>& population, std::size_t evaluated,
                           std::size_t duplicates, std::size_t rejected) {
    GenerationRecord record;
    record.generation = generation;
    record.population = population.size();
    record.evaluated = evaluated;
    record.duplicates = duplicates;
    record.rejected = rejected;
    if (!population.empty()) {
        record.best = population.front().fitness;
        double total = 0.0;
        for (const auto& individual : population)
            total += individual.fitness;
        record.mean = total / static_cast<double>(population.size());
    }
    return record;
}

} // namespace

SearchResult run_program_search(const FeatureLibrary& library, const SearchConfig& config,
                                const FitnessFunction& fitness) {
    if (config.population_size < 2)
        throw std::invalid_argument("集団の大きさは2以上である必要があります");
    if (config.offspring_per_generation < 1)
        throw std::invalid_argument("1世代の子の試行数は1以上である必要があります");
    if (!std::isfinite(config.complexity_penalty) || config.complexity_penalty < 0.0)
        throw std::invalid_argument("複雑さの罰則は0以上の有限値である必要があります");

    SplitMix64 rng(config.seed);
    SearchResult result;
    std::set<std::string> seen;
    std::vector<Individual> population;

    // 初期集団（identity の重複は作り直す）
    std::size_t attempts = 0;
    while (population.size() < config.population_size) {
        if (++attempts > config.population_size * kInitialAttemptsPerMember)
            throw std::runtime_error("初期集団の多様性が不足しています");
        Node root = random_program(rng, library, config.limits);
        const std::string hash = program_hash(root, library);
        if (!seen.insert(hash).second)
            continue;
        const double value = evaluate_node(root, fitness, config, result.evaluations);
        population.push_back(make_individual(std::move(root), library, 0, value, {}));
    }
    sort_by_fitness(population);
    result.champion = population.front();
    result.hall_of_fame.push_back(population.front());
    result.history.push_back(summarize(0, population, population.size(), 0, 0));

    for (std::size_t generation = 1; generation <= config.generations; ++generation) {
        std::vector<Individual> offspring;
        std::size_t duplicates = 0;
        std::size_t rejected = 0;
        for (std::size_t trial = 0; trial < config.offspring_per_generation; ++trial) {
            const Individual& parent = tournament(population, rng);
            // 0: 係数変異、1: 構造変異、2: 交叉（係数と構造と交叉を別の種類として記録する）
            const std::uint64_t choice = rng.below(3);
            MutationOutcome outcome;
            std::string op;
            const Individual* mate = nullptr;
            if (choice == 2) {
                mate = &tournament(population, rng);
                outcome = crossover_programs(parent.root, mate->root, rng, library, config.limits);
                op = "subtree_crossover with " + mate->hash;
            } else {
                outcome = mutate_program(parent.root, choice == 0 ? MutationKind::Coefficient : MutationKind::Structure,
                                         rng, library, config.limits);
                op = outcome.op;
            }
            if (!outcome.applied) {
                ++rejected;
                continue;
            }
            const std::string hash = program_hash(outcome.child, library);
            if (!seen.insert(hash).second) {
                ++duplicates;
                continue;
            }
            std::vector<Provenance> lineage = parent.lineage;
            lineage.push_back(Provenance{generation, outcome.kind, op, parent.hash, hash});
            const double value = evaluate_node(outcome.child, fitness, config, result.evaluations);
            offspring.push_back(
                make_individual(std::move(outcome.child), library, generation, value, std::move(lineage)));
        }

        // 親と子を合わせ、適応度の高い順に残す（最良の個体は必ず残る）
        const std::size_t evaluated = offspring.size();
        population.insert(population.end(), std::make_move_iterator(offspring.begin()),
                          std::make_move_iterator(offspring.end()));
        sort_by_fitness(population);
        if (population.size() > config.population_size)
            population.resize(config.population_size);

        if (population.front().fitness > result.champion.fitness)
            result.champion = population.front();
        result.hall_of_fame.push_back(population.front());
        result.history.push_back(summarize(generation, population, evaluated, duplicates, rejected));
    }
    result.population = population;
    return result;
}

HeldoutCheck check_heldout(const Individual& champion, const FitnessFunction& heldout, double reference_score,
                           double train_fitness, const AntiOverfitPolicy& policy) {
    if (!std::isfinite(policy.min_margin) || policy.min_margin < 0.0 || !std::isfinite(policy.max_gap) ||
        policy.max_gap < 0.0)
        throw std::invalid_argument("過適合の閾値は0以上の有限値である必要があります");
    HeldoutCheck check;
    check.train_fitness = train_fitness;
    check.heldout_score = heldout(champion.root);
    check.reference_score = reference_score;
    check.gap = train_fitness - check.heldout_score;
    // 両方の閾値を事前に決めた値で判定する（学習で得た値の大きさに応じて変えない）
    const bool beats_reference = check.heldout_score >= reference_score + policy.min_margin;
    const bool gap_small = check.gap <= policy.max_gap;
    check.passes = beats_reference && gap_small;
    return check;
}

HeldoutCheck check_heldout(const Individual& champion, const FitnessFunction& heldout, double reference_score,
                           double train_fitness) {
    return check_heldout(champion, heldout, reference_score, train_fitness, AntiOverfitPolicy{});
}

} // namespace kadoka::evaluation_program
