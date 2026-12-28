#include "kadoka/annealing/simulated_annealing.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::annealing {

namespace {

// {
//   責務: [uniform_index: 0以上bound未満の整数を剰余の偏りなく一様に返す],
//   引数: [rng: 乱数源] [bound: 上限（1以上）],
//   戻り値: [index: 0以上bound未満の値（bound が1以下なら0）],
//   処理: [1: bound で割り切れる範囲の上限 limit を求める] [2: 乱数が limit 以上なら引き直す] [3: 残った値の bound での余りを返す],
//   副作用: [rng の状態を進める],
//   エラー: [なし]
// }
std::size_t uniform_index(std::mt19937_64& rng, std::size_t bound) {
    if (bound <= 1) {
        return 0;
    }
    const std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t limit = max - max % static_cast<std::uint64_t>(bound);
    std::uint64_t value = rng();
    while (value >= limit) {
        value = rng();
    }
    return static_cast<std::size_t>(value % static_cast<std::uint64_t>(bound));
}

// {
//   責務: [uniform_unit: 0以上1未満の実数を、実装系に依らず上位53ビットから作る],
//   引数: [rng: 乱数源],
//   戻り値: [value: 0以上1未満の値],
//   処理: [1: 乱数の上位53ビットを取り出す] [2: 2^53 で割る],
//   副作用: [rng の状態を進める],
//   エラー: [なし]
// }
double uniform_unit(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

// {
//   責務: [validate_config: 探索の設定が契約を満たすかを確認し、満たさなければ例外を送出する],
//   引数: [config: 探索の設定],
//   戻り値: [なし],
//   処理: [1: 冷却率が0以上1以下か確認する] [2: 初期温度が指定されていれば有限で0以上か確認する] [3: 未指定なら校正の標本数が1以上か確認する],
//   副作用: [なし],
//   エラー: [契約違反の時 std::invalid_argument]
// }
void validate_config(const AnnealingConfig& config) {
    if (!(config.cooling_rate >= 0.0 && config.cooling_rate <= 1.0)) {
        throw std::invalid_argument("cooling_rate must be in [0, 1]");
    }
    if (config.initial_temperature) {
        const double temperature = *config.initial_temperature;
        if (!std::isfinite(temperature) || temperature < 0.0) {
            throw std::invalid_argument("initial_temperature must be finite and non-negative");
        }
    } else if (config.calibration_samples == 0) {
        throw std::invalid_argument("calibration_samples must be at least 1 when initial_temperature is unset");
    }
}

} // namespace

// {
//   責務: [run_simulated_annealing: 候補番号の範囲を近傍への遷移で歩き、評価値の大きい候補を最良として返す],
//   処理: [1: 設定を検証する] [2: seedで候補の並べ替えを決め、先頭の候補を初期状態として評価する]
//   [3: 初期温度が未指定なら後続の候補との評価差の中央値で校正する] [4: 反復ごとに現在以外の候補を提案し、受理判定して温度を冷やす]
//   [5: 予算切れ・反復上限で止め、最良の候補を返す],
//   引数: [candidate_count: 候補の数] [config: 探索の設定] [scorer: 候補の評価関数],
//   戻り値: [result: 最良候補・評価・反復の記録・温度・停止理由],
//   副作用: [評価関数を呼ぶ（候補ごとに高々1回）],
//   エラー: [設定が契約を満たさない時 std::invalid_argument]
// }
AnnealingResult run_simulated_annealing(std::size_t candidate_count, const AnnealingConfig& config,
                                        const RootScorer& scorer) {
    validate_config(config);
    AnnealingResult out;
    if (candidate_count == 0) {
        out.stop = StopReason::NoCandidates;
        return out;
    }

    std::mt19937_64 rng(config.seed);
    std::vector<std::size_t> order(candidate_count);
    std::iota(order.begin(), order.end(), std::size_t{0});
    for (std::size_t i = candidate_count - 1; i > 0; --i) {
        std::swap(order[i], order[uniform_index(rng, i + 1)]);
    }

    // 評価の結果を覚える。同じ候補は2回評価しない
    std::vector<std::optional<int>> cache(candidate_count);
    const auto evaluate = [&](std::size_t index) -> std::optional<int> {
        if (cache[index]) {
            return cache[index];
        }
        const std::optional<int> score = scorer(index);
        if (!score) {
            return std::nullopt;
        }
        cache[index] = score;
        ++out.evaluations;
        // 最良は受理と独立に保持する。同点なら先に評価した候補を残す
        if (!out.best_index || *score > out.best_score) {
            out.best_index = index;
            out.best_score = *score;
        }
        return score;
    };

    const std::size_t start = order.front();
    out.initial_index = start;
    const std::optional<int> start_score = evaluate(start);
    if (!start_score) {
        out.stop = StopReason::BudgetExhausted;
        return out;
    }
    if (candidate_count == 1) {
        out.stop = StopReason::SingleCandidate;
        return out;
    }

    // 初期温度: 指定があればそれ、無ければ後続の候補との評価差の下側の中央値（1未満なら1）
    double temperature = 0.0;
    if (config.initial_temperature) {
        temperature = *config.initial_temperature;
    } else {
        const std::size_t samples = std::min(config.calibration_samples, candidate_count - 1);
        std::vector<long long> differences;
        differences.reserve(samples);
        for (std::size_t i = 1; i <= samples; ++i) {
            const std::optional<int> score = evaluate(order[i]);
            if (!score) {
                out.stop = StopReason::BudgetExhausted;
                return out;
            }
            const long long delta = static_cast<long long>(*score) - *start_score;
            differences.push_back(delta < 0 ? -delta : delta);
        }
        std::sort(differences.begin(), differences.end());
        temperature = std::max(1.0, static_cast<double>(differences[(differences.size() - 1) / 2]));
    }
    out.initial_temperature = temperature;

    std::size_t current = start;
    int current_score = *start_score;
    out.stop = StopReason::IterationLimit;
    for (std::size_t iteration = 0; iteration < config.max_iterations; ++iteration) {
        // 現在の候補以外から一様に選ぶ（現在の番号を飛ばした範囲へ写す）
        const std::size_t r = uniform_index(rng, candidate_count - 1);
        const std::size_t proposal = r < current ? r : r + 1;
        const std::optional<int> score = evaluate(proposal);
        if (!score) {
            out.stop = StopReason::BudgetExhausted;
            return out;
        }

        // Δ が0以上なら受理。負なら温度が正の時だけ確率 exp(Δ/T) で受理する（温度0では悪化を受理しない）
        const long long delta = static_cast<long long>(*score) - current_score;
        bool accept = delta >= 0;
        if (!accept && temperature > 0.0) {
            accept = uniform_unit(rng) < std::exp(static_cast<double>(delta) / temperature);
        }

        out.proposals.push_back(proposal);
        out.accepted.push_back(accept);
        out.temperatures.push_back(temperature);
        if (accept) {
            current = proposal;
            current_score = *score;
        }
        out.best_history.push_back(out.best_score);
        ++out.iterations;
        temperature *= config.cooling_rate;
    }
    out.final_temperature = temperature;
    return out;
}

} // namespace kadoka::annealing
