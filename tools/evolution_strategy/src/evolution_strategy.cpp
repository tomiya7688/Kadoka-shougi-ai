#include "kadoka/evolution/evolution_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::evolution {

namespace {

/*
{
  "責務": { "validate_config": "進化戦略の設定が仕様の範囲にあるかを検査する" },
  "処理": [
    "集団サイズが1以上で、親の数が1以上 population_size 以下かを検査する",
    "標準偏差が有限で0より大きいか、学習率が0より大きく1以下かを検査する"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": { "なし": "値を返さない。範囲外なら例外を送出する" },
  "副作用": [],
  "エラー": { "std::invalid_argument": "範囲外の設定" },
  "補足": []
}
*/
void validate_config(const EsConfig& config) {
    if (config.population_size == 0) {
        throw std::invalid_argument("population_size は1以上が必要です");
    }
    if (config.parent_count == 0 || config.parent_count > config.population_size) {
        throw std::invalid_argument("parent_count は1以上 population_size 以下が必要です");
    }
    if (!(config.initial_sigma > 0.0) || !std::isfinite(config.initial_sigma)) {
        throw std::invalid_argument("initial_sigma は有限で0より大きい必要があります");
    }
    if (!(config.min_sigma > 0.0) || !std::isfinite(config.min_sigma)) {
        throw std::invalid_argument("min_sigma は有限で0より大きい必要があります");
    }
    if (!(config.variance_learning_rate > 0.0) || config.variance_learning_rate > 1.0) {
        throw std::invalid_argument("variance_learning_rate は0より大きく1以下が必要です");
    }
}

/*
{
  "責務": { "check_distribution": "分布の平均と分散の次元が揃い、値が有効かを検査する" },
  "処理": [
    "次元数が1以上で、平均と分散が同じ長さかを検査する",
    "平均が有限か、分散が有限で0より大きいかを検査する"
  ],
  "引数": { "state": "検査する分布" },
  "戻り値": { "なし": "値を返さない。無効なら例外を送出する" },
  "副作用": [],
  "エラー": { "std::invalid_argument": "次元が揃わない、または値が無効" },
  "補足": []
}
*/
void check_distribution(const EsState& state) {
    if (state.mean.empty() || state.mean.size() != state.variance.size()) {
        throw std::invalid_argument("平均と分散は1次元以上で同じ次元数が必要です");
    }
    for (std::size_t j = 0; j < state.mean.size(); ++j) {
        if (!std::isfinite(state.mean[j])) {
            throw std::invalid_argument("平均は有限な値だけでなければなりません");
        }
        if (!(state.variance[j] > 0.0) || !std::isfinite(state.variance[j])) {
            throw std::invalid_argument("分散は有限で0より大きい必要があります");
        }
    }
}

/*
{
  "責務": { "splitmix64": "元の値から、乱数seedに使える散らばった64ビットの値を作る" },
  "処理": [
    "定数を加えて状態を進める",
    "上位と下位の bit を混ぜる乗算と shift を3回行う"
  ],
  "引数": { "value": "元になる値" },
  "戻り値": { "mixed": "散らした64ビットの値" },
  "副作用": [],
  "エラー": {},
  "補足": ["同じ入力からは同じ値になる。世代ごとの乱数seedを作るのに使う"]
}
*/
std::uint64_t splitmix64(std::uint64_t value) {
    std::uint64_t z = value + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "standard_normal": "標準正規分布に従う乱数を1つ作る" },
  "処理": [
    "上位53ビットから (0,1) の一様乱数を2つ作る（0を避けるため0.5を足す）",
    "Box-Muller 法で標準正規の値に変換する"
  ],
  "引数": { "rng": "乱数源" },
  "戻り値": { "value": "平均0・分散1の乱数" },
  "副作用": ["rng の状態を2回進める"],
  "エラー": {},
  "補足": ["std::normal_distribution は実装系で値が変わるため使わない"]
}
*/
double standard_normal(std::mt19937_64& rng) {
    // 2^-53 を掛けて (0,1) の一様乱数にする。
    const double scale = 1.0 / 9007199254740992.0;
    const double u1 = (static_cast<double>(rng() >> 11) + 0.5) * scale;
    const double u2 = (static_cast<double>(rng() >> 11) + 0.5) * scale;
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
}

/*
{
  "責務": { "recombination_weights": "上位の親に付ける、順位に対して対数的に減る重みを作る" },
  "処理": [
    "順位 i+1 の重みを ln(μ+1/2) - ln(i+1) で作る（μ以下の順位では必ず正）",
    "重みの和で割り、和が1になるように正規化する"
  ],
  "引数": { "parent_count": "親の数（1以上）" },
  "戻り値": { "weights": "順位の高い順に並んだ重みの列（和は1）" },
  "副作用": [],
  "エラー": {},
  "補足": ["親が1つなら重みは1だけになる"]
}
*/
std::vector<double> recombination_weights(std::size_t parent_count) {
    std::vector<double> weights(parent_count);
    const double mu = static_cast<double>(parent_count);
    for (std::size_t i = 0; i < parent_count; ++i) {
        weights[i] = std::log(mu + 0.5) - std::log(static_cast<double>(i + 1));
    }
    const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
    for (double& weight : weights) {
        weight /= total;
    }
    return weights;
}

} // namespace

/*
{
  "責務": { "make_initial_state": "初期の平均から、初期の標準偏差で揃えた世代0の分布を作る" },
  "処理": [
    "設定を検査する",
    "平均が空でなく、すべて有限かを検査する",
    "分散を initial_sigma の2乗で次元ごとに揃え、min_sigma の2乗で底上げする",
    "世代数0の状態を返す"
  ],
  "引数": {
    "initial_mean": "探索分布の初期の中心（次元数を決める）",
    "config": "進化戦略の設定"
  },
  "戻り値": { "state": "世代0の初期分布" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定が範囲外、initial_mean が空、または有限でない値を含む時"
  },
  "補足": ["分散の初期値にも min_sigma の2乗の下限を適用する"]
}
*/
EsState make_initial_state(const std::vector<double>& initial_mean, const EsConfig& config) {
    validate_config(config);
    if (initial_mean.empty()) {
        throw std::invalid_argument("initial_mean は1次元以上が必要です");
    }
    for (double value : initial_mean) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("initial_mean は有限な値だけでなければなりません");
        }
    }
    EsState state;
    state.mean = initial_mean;
    const double floor_variance = config.min_sigma * config.min_sigma;
    const double initial_variance = std::max(config.initial_sigma * config.initial_sigma, floor_variance);
    state.variance.assign(initial_mean.size(), initial_variance);
    state.generation = 0;
    return state;
}

/*
{
  "責務": { "sample_population": "現在の分布から、世代ごとに決まる乱数で候補を population_size 個生成する" },
  "処理": [
    "設定と分布を検査する",
    "seed と現在の世代数から、その世代専用の乱数seedを作る",
    "次元ごとに標準正規の乱数を作り、候補 = 平均 + 標準偏差 * 乱数 として並べる"
  ],
  "引数": {
    "state": "現在の分布",
    "config": "進化戦略の設定"
  },
  "戻り値": { "population": "候補の列。各候補は次元数と同じ長さ" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定が範囲外、または分布の次元が揃っていない時"
  },
  "補足": ["同じ state と config からは同じ候補列になる"]
}
*/
std::vector<std::vector<double>> sample_population(const EsState& state, const EsConfig& config) {
    validate_config(config);
    check_distribution(state);
    // 世代ごとに別の乱数列を使い、各世代の結果が世代の順序だけに依存するようにする。
    std::mt19937_64 rng(splitmix64(config.seed ^ splitmix64(static_cast<std::uint64_t>(state.generation))));
    const std::size_t dimension = state.mean.size();
    std::vector<std::vector<double>> population(config.population_size, std::vector<double>(dimension));
    for (auto& candidate : population) {
        for (std::size_t j = 0; j < dimension; ++j) {
            candidate[j] = state.mean[j] + std::sqrt(state.variance[j]) * standard_normal(rng);
        }
    }
    return population;
}

/*
{
  "責務": { "rank_by_fitness": "適応度の大きい順に候補の番号を並べる" },
  "処理": [
    "適応度が有限かを検査する",
    "番号の列を作る",
    "適応度の大きい順に安定ソートする（同点は番号の小さい方を先にする）"
  ],
  "引数": { "fitness": "候補ごとの適応度（番号順）" },
  "戻り値": { "ranking": "適応度の大きい順に並べた候補番号の列" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "適応度に有限でない値を含む時"
  },
  "補足": ["同じ入力からは同じ順位になる"]
}
*/
std::vector<std::size_t> rank_by_fitness(const std::vector<double>& fitness) {
    for (double value : fitness) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("適応度は有限な値だけでなければなりません");
        }
    }
    std::vector<std::size_t> ranking(fitness.size());
    std::iota(ranking.begin(), ranking.end(), std::size_t{0});
    std::stable_sort(ranking.begin(), ranking.end(),
                     [&fitness](std::size_t lhs, std::size_t rhs) { return fitness[lhs] > fitness[rhs]; });
    return ranking;
}

/*
{
  "責務": { "update_distribution": "適応度の上位の候補から、平均と次元ごとの分散を進化戦略の式で更新する" },
  "処理": [
    "設定・分布・候補と適応度の長さと次元を検査する",
    "rank_by_fitness で順位を求め、上位 parent_count 個に重みを付ける",
    "新しい平均を、上位の候補の重み付き和で作る",
    "分散を、旧分散と重み付きの二乗偏差（旧平均からの距離）を学習率で混ぜて作り、min_sigma の2乗で底上げする",
    "世代数を1増やす"
  ],
  "引数": {
    "state": "更新前の分布",
    "config": "進化戦略の設定",
    "population": "sample_population が返した候補の列",
    "fitness": "候補ごとの適応度（population と同じ順）"
  },
  "戻り値": { "state": "更新後の分布" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定が範囲外、長さや次元が揃わない、または適応度が有限でない時"
  },
  "補足": ["候補数が parent_count より少なければ、全候補を親にする"]
}
*/
EsState update_distribution(const EsState& state, const EsConfig& config,
                            const std::vector<std::vector<double>>& population, const std::vector<double>& fitness) {
    validate_config(config);
    check_distribution(state);
    if (population.size() != fitness.size()) {
        throw std::invalid_argument("population と fitness の長さは同じである必要があります");
    }
    if (population.empty()) {
        throw std::invalid_argument("候補が1つも無い世代では更新できません");
    }
    const std::size_t dimension = state.mean.size();
    for (const auto& candidate : population) {
        if (candidate.size() != dimension) {
            throw std::invalid_argument("候補の次元数が分布と揃っていません");
        }
    }

    const std::vector<std::size_t> ranking = rank_by_fitness(fitness);
    const std::size_t parents = std::min(config.parent_count, population.size());
    const std::vector<double> weights = recombination_weights(parents);

    EsState next;
    next.mean.assign(dimension, 0.0);
    next.variance.assign(dimension, 0.0);
    next.generation = state.generation + 1;

    // 上位の親の重み付き平均を新しい平均にし、旧平均からの二乗偏差の重み付き和を標本分散にする。
    for (std::size_t rank = 0; rank < parents; ++rank) {
        const auto& parent = population[ranking[rank]];
        for (std::size_t j = 0; j < dimension; ++j) {
            next.mean[j] += weights[rank] * parent[j];
            const double deviation = parent[j] - state.mean[j];
            next.variance[j] += weights[rank] * deviation * deviation;
        }
    }

    // 旧分散と標本分散を学習率で混ぜ、下限より小さくならないように底上げする。
    const double rate = config.variance_learning_rate;
    const double floor_variance = config.min_sigma * config.min_sigma;
    for (std::size_t j = 0; j < dimension; ++j) {
        const double mixed = (1.0 - rate) * state.variance[j] + rate * next.variance[j];
        next.variance[j] = std::max(mixed, floor_variance);
    }
    return next;
}

/*
{
  "責務": { "run_evolution_strategy": "初期の平均から世代ごとに候補を生成・評価・更新し、適応度の最も高い構成を返す" },
  "処理": [
    "make_initial_state で初期分布を作る",
    "世代数の上限まで sample_population で候補を作り、順に適応度関数で評価する",
    "評価が nullopt を返したら、その世代の更新を行わず BudgetExhausted で止める",
    "全候補を評価したら update_distribution で分布を更新し、世代ごとの最良を記録する"
  ],
  "引数": {
    "initial_mean": "探索分布の初期の中心",
    "config": "進化戦略の設定",
    "fitness": "構成の適応度を返す関数"
  },
  "戻り値": { "result": "最良候補・評価の回数・世代ごとの最良の記録・最終分布・停止理由" },
  "副作用": ["適応度関数を候補ごとに1回呼ぶ（予算切れの1回を除く）"],
  "エラー": {
    "std::invalid_argument": "make_initial_state と同じ条件、適応度関数が空、または適応度が有限でない時"
  },
  "補足": ["generations が0なら評価せず GenerationLimit で止める"]
}
*/
EsResult run_evolution_strategy(const std::vector<double>& initial_mean, const EsConfig& config,
                                const FitnessFunction& fitness) {
    EsResult result;
    result.final_state = make_initial_state(initial_mean, config);
    if (!fitness) {
        throw std::invalid_argument("適応度関数が空です");
    }

    for (std::size_t generation = 0; generation < config.generations; ++generation) {
        const std::vector<std::vector<double>> population = sample_population(result.final_state, config);
        std::vector<double> scores;
        scores.reserve(population.size());
        for (const auto& candidate : population) {
            ++result.evaluations;
            const std::optional<double> score = fitness(candidate);
            if (!score.has_value()) {
                // 予算切れは評価の途中で止める。この世代は更新せず、分布は直前の状態のまま残す。
                result.stop = StopReason::BudgetExhausted;
                return result;
            }
            if (!std::isfinite(*score)) {
                throw std::invalid_argument("適応度は有限な値だけでなければなりません");
            }
            // 同点は先に評価した候補を最良として残す。
            if (!result.best_genes.has_value() || *score > result.best_fitness) {
                result.best_genes = candidate;
                result.best_fitness = *score;
            }
            scores.push_back(*score);
        }
        result.final_state = update_distribution(result.final_state, config, population, scores);
        result.generations = result.final_state.generation;
        result.best_history.push_back(result.best_fitness);
    }
    result.stop = StopReason::GenerationLimit;
    return result;
}

} // namespace kadoka::evolution
