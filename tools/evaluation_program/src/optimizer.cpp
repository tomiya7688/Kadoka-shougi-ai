#include "kadoka/evaluation_program/optimizer.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace kadoka::evaluation_program {
namespace {

// 変異の割合（0から9の乱数で振り分ける）。係数変異は0〜3、構造変異は4〜6、交叉は7〜9。
constexpr std::uint64_t kCoefficientBound = 4;
constexpr std::uint64_t kStructureBound = 7;

/*
{
  "責務": {
    "better": "2個体のうち、どちらが良いかを判定する（適応度が高い、次に式が小さい、次に hash が小さい）"
  },
  "処理": [
    "1: 適応度を比べる",
    "2: 同じなら費用を比べる",
    "3: 同じなら hash を比べる"
  ],
  "引数": {
    "a": "個体",
    "b": "個体"
  },
  "戻り値": {
    "better": "a が b より良ければ true"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool better(const Individual& a, const Individual& b) {
    if (a.fitness != b.fitness)
        return a.fitness > b.fitness;
    const auto cost_a = program_cost(a.program);
    const auto cost_b = program_cost(b.program);
    if (cost_a != cost_b)
        return cost_a < cost_b;
    return a.hash < b.hash;
}

/*
{
  "責務": {
    "summarize": "集団から1世代の要約を作る"
  },
  "処理": [
    "1: 最良と平均の適応度を求める",
    "2: 最良の hash を記録する",
    "3: 評価と捨てた数を入れる"
  ],
  "引数": {
    "population": "集団（空でないこと）",
    "generation": "世代",
    "counters": "評価・命中・重複・検査の数"
  },
  "戻り値": {
    "summary": "要約"
  },
  "副作用": {},
  "エラー": {}
}
*/
GenerationSummary summarize(const std::vector<Individual>& population, const int generation,
                            const GenerationSummary& counters) {
    GenerationSummary summary = counters;
    summary.generation = generation;
    if (population.empty())
        return summary;
    const auto best = std::max_element(population.begin(), population.end(),
                                       [](const Individual& a, const Individual& b) { return better(b, a); });
    double total = 0.0;
    for (const auto& individual : population)
        total += individual.fitness;
    summary.best_fitness = best->fitness;
    summary.mean_fitness = total / static_cast<double>(population.size());
    summary.best_hash = best->hash;
    return summary;
}

/*
{
  "責務": {
    "tournament": "トーナメントで親を1個体選ぶ"
  },
  "処理": [
    "1: 集団から指定の人数を一様に選ぶ",
    "2: その中で最も良い個体の添字を返す"
  ],
  "引数": {
    "population": "集団",
    "size": "人数",
    "rng": "乱数器"
  },
  "戻り値": {
    "index": "選ばれた個体の添字"
  },
  "副作用": [
    "rng の内部状態を進める"
  ],
  "エラー": {}
}
*/
std::size_t tournament(const std::vector<Individual>& population, const int size, SplitMix64& rng) {
    std::size_t best = static_cast<std::size_t>(rng.below(population.size()));
    for (int i = 1; i < size; ++i) {
        const auto candidate = static_cast<std::size_t>(rng.below(population.size()));
        if (better(population[candidate], population[best]))
            best = candidate;
    }
    return best;
}

/*
{
  "責務": {
    "make_individual": "式から個体を作る（hash を計算し、適応度は評価済みの値か新しい評価で求める）"
  },
  "処理": [
    "1: hash を計算する",
    "2: キャッシュにあれば再利用する",
    "3: 無ければ適応度を計算してキャッシュへ入れる"
  ],
  "引数": {
    "program": "検査済みの式",
    "provenance": "系譜",
    "generation": "世代",
    "fitness": "適応度の関数",
    "cache": "hash と適応度の対応",
    "counters": "要約の数"
  },
  "戻り値": {
    "individual": "個体"
  },
  "副作用": [
    "cache と counters を更新する"
  ],
  "エラー": {}
}
*/
Individual make_individual(Node program, const Provenance& provenance, const int generation,
                           const FitnessFunction& fitness, std::unordered_map<std::string, double>& cache,
                           GenerationSummary& counters) {
    Individual individual;
    individual.hash = program_hash(program);
    const auto cached = cache.find(individual.hash);
    if (cached != cache.end()) {
        individual.fitness = cached->second;
        ++counters.cache_hits;
    } else {
        individual.fitness = fitness(program);
        cache.emplace(individual.hash, individual.fitness);
        ++counters.evaluated;
    }
    individual.program = std::move(program);
    individual.provenance = provenance;
    individual.generation = generation;
    return individual;
}

/*
{
  "責務": {
    "update_hall": "殿堂を更新する（歴代と今の集団から、hash の重複を除いて上位を残す）"
  },
  "処理": [
    "1: 殿堂と集団を合わせる",
    "2: 良い順に並べる",
    "3: hash が重複する個体を除く",
    "4: 上位の数に切る"
  ],
  "引数": {
    "hall": "殿堂",
    "population": "今の集団",
    "size": "殿堂の大きさ"
  },
  "戻り値": {
    "hall": "更新後の殿堂"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<Individual> update_hall(std::vector<Individual> hall, const std::vector<Individual>& population,
                                    const std::size_t size) {
    hall.insert(hall.end(), population.begin(), population.end());
    std::stable_sort(hall.begin(), hall.end(), better);
    std::unordered_set<std::string> seen;
    std::vector<Individual> kept;
    for (auto& individual : hall) {
        if (kept.size() >= size)
            break;
        if (seen.insert(individual.hash).second)
            kept.push_back(std::move(individual));
    }
    return kept;
}

/*
{
  "責務": {
    "validate_config": "進化の条件が有効かを確かめる"
  },
  "処理": [
    "1: 集団・エリート・選択・殿堂の大きさを確かめる",
    "2: 世代数を確かめる"
  ],
  "引数": {
    "config": "進化の条件"
  },
  "戻り値": [],
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "不正なら"
  }
}
*/
void validate_config(const OptimizerConfig& config) {
    if (config.population_size < 2)
        throw std::invalid_argument("集団の大きさは2以上にしてください");
    if (config.elite_count < 1 || config.elite_count >= config.population_size)
        throw std::invalid_argument("エリート数は1以上で集団より小さくしてください");
    if (config.tournament_size < 1)
        throw std::invalid_argument("トーナメントの人数は1以上にしてください");
    if (config.hall_of_fame_size < 1)
        throw std::invalid_argument("殿堂の大きさは1以上にしてください");
    if (config.generations < 0)
        throw std::invalid_argument("世代数は0以上にしてください");
}

} // namespace

/*
{
  "責務": {
    "run_search": "初期集団から世代を重ね、殿堂を残す進化を行う"
  },
  "処理": [
    "1: 設定を検査する",
    "2: ランダムな式で初期集団を作る",
    "3: 各世代で、エリートを残し、トーナメントで親を選び、子を作って検査・重複除去・評価する",
    "4: 殿堂を更新し要約を残す"
  ],
  "引数": {
    "config": "進化の条件",
    "fitness": "適応度の関数（同じ式には同じ値を返すこと）"
  },
  "戻り値": {
    "outcome": "進化の結果"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "設定が不正なら"
  }
}
*/
SearchOutcome run_search(const OptimizerConfig& config, const FitnessFunction& fitness) {
    validate_config(config);
    SplitMix64 rng(config.seed);
    std::unordered_map<std::string, double> cache;
    SearchOutcome outcome;
    const auto population_size = static_cast<std::size_t>(config.population_size);
    // 重複や検査で落ちた子を何度も作り直すための上限。
    const int attempt_limit = config.population_size * 20;

    // 0世代目: ランダムな式で集団を作る。
    GenerationSummary counters;
    std::vector<Individual> population;
    std::unordered_set<std::string> seen;
    for (int attempt = 0; attempt < attempt_limit && population.size() < population_size; ++attempt) {
        Node program = random_program(rng, config.limits);
        if (check_program(program, config.limits))
            continue;
        const auto hash = program_hash(program);
        if (!seen.insert(hash).second) {
            ++counters.duplicates_skipped;
            continue;
        }
        population.push_back(make_individual(std::move(program), Provenance{}, 0, fitness, cache, counters));
    }
    outcome.generations.push_back(summarize(population, 0, counters));
    outcome.hall_of_fame = update_hall({}, population, static_cast<std::size_t>(config.hall_of_fame_size));

    for (int generation = 1; generation <= config.generations; ++generation) {
        GenerationSummary next_counters;
        // エリートは良い順に次の世代へそのまま残す。
        std::vector<Individual> sorted = population;
        std::stable_sort(sorted.begin(), sorted.end(), better);
        std::vector<Individual> next;
        std::unordered_set<std::string> next_seen;
        for (std::size_t i = 0; i < static_cast<std::size_t>(config.elite_count) && i < sorted.size(); ++i) {
            next_seen.insert(sorted[i].hash);
            next.push_back(sorted[i]);
        }

        for (int attempt = 0; attempt < attempt_limit && next.size() < population_size; ++attempt) {
            const std::size_t parent_index = tournament(population, config.tournament_size, rng);
            const Individual& parent = population[parent_index];
            const auto roll = rng.below(10);

            std::optional<Node> child;
            Provenance provenance;
            provenance.parent_hash = parent.hash;
            provenance.generation = generation;
            if (roll < kCoefficientBound) {
                provenance.kind = MutationKind::Coefficient;
                child = mutate_coefficient(parent.program, rng);
            } else if (roll < kStructureBound) {
                provenance.kind = MutationKind::Structure;
                child = mutate_structure(parent.program, rng, config.limits);
            } else {
                const std::size_t mate_index = tournament(population, config.tournament_size, rng);
                const Individual& mate = population[mate_index];
                provenance.kind = MutationKind::Crossover;
                provenance.second_parent_hash = mate.hash;
                child = crossover(parent.program, mate.program, rng);
                if (!child) {
                    // 同じ型の部分木が見つからないときは構造変異で代える。
                    provenance.kind = MutationKind::Structure;
                    provenance.second_parent_hash.clear();
                    child = mutate_structure(parent.program, rng, config.limits);
                }
            }

            if (check_program(*child, config.limits)) {
                ++next_counters.invalid_rejected;
                continue;
            }
            const auto hash = program_hash(*child);
            if (!next_seen.insert(hash).second) {
                ++next_counters.duplicates_skipped;
                continue;
            }
            next.push_back(make_individual(std::move(*child), provenance, generation, fitness, cache, next_counters));
        }

        population = std::move(next);
        outcome.hall_of_fame = update_hall(std::move(outcome.hall_of_fame), population,
                                           static_cast<std::size_t>(config.hall_of_fame_size));
        outcome.generations.push_back(summarize(population, generation, next_counters));
    }
    outcome.population = std::move(population);
    return outcome;
}

/*
{
  "責務": {
    "tune_constants": "式の定数を係数変異の山登りで調整する（定数だけを変え、改善した変異だけを受け入れる）"
  },
  "処理": [
    "1: 元の式の適応度を求める",
    "2: 係数変異で候補を作る",
    "3: 検査を通り、適応度が厳密に上がった候補だけを採用する",
    "4: trials 回繰り返す"
  ],
  "引数": {
    "program": "元の式",
    "fitness": "適応度",
    "trials": "試す回数",
    "seed": "乱数の種",
    "limits": "式の検査の上限"
  },
  "戻り値": {
    "best": "調整後の式（改善が無ければ元の式）"
  },
  "副作用": {},
  "エラー": {}
}
*/
Node tune_constants(const Node& program, const FitnessFunction& fitness, const int trials, const std::uint64_t seed,
                    const DslLimits& limits) {
    SplitMix64 rng(seed);
    Node best = program;
    double best_fitness = fitness(best);
    for (int trial = 0; trial < trials; ++trial) {
        Node candidate = mutate_coefficient(best, rng);
        if (check_program(candidate, limits))
            continue;
        const double value = fitness(candidate);
        if (value > best_fitness) {
            best_fitness = value;
            best = std::move(candidate);
        }
    }
    return best;
}

/*
{
  "責務": {
    "tune_constants_random_search": "式の定数を一様乱数で繰り返し置き換えて調整する（定数だけを変え、改善した候補だけを受け入れる）"
  },
  "処理": [
    "1: 元の式の適応度を求める",
    "2: 定数の1つを一様乱数の値に置き換えた候補を作る",
    "3: 検査を通り、適応度が厳密に上がった候補だけを採用する",
    "4: trials 回繰り返す"
  ],
  "引数": {
    "program": "元の式",
    "fitness": "適応度",
    "trials": "試す回数",
    "seed": "乱数の種",
    "limits": "式の検査の上限"
  },
  "戻り値": {
    "best": "調整後の式（改善が無ければ元の式）"
  },
  "副作用": {},
  "エラー": {}
}
*/
Node tune_constants_random_search(const Node& program, const FitnessFunction& fitness, const int trials,
                                  const std::uint64_t seed, const DslLimits& limits) {
    SplitMix64 rng(seed);
    Node best = program;
    double best_fitness = fitness(best);
    for (int trial = 0; trial < trials; ++trial) {
        Node candidate = mutate_constant_random(best, rng);
        if (check_program(candidate, limits))
            continue;
        const double value = fitness(candidate);
        if (value > best_fitness) {
            best_fitness = value;
            best = std::move(candidate);
        }
    }
    return best;
}

} // namespace kadoka::evaluation_program
