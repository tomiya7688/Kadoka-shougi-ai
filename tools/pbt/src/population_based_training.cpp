#include "kadoka/pbt/population_based_training.hpp"

#include "kadoka/tuning/auto_tuning.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::pbt {
namespace {

// 摂動の倍率。Population Based Training で一般に使われる0.8倍と1.2倍
constexpr double kPerturbLow = 0.8;
constexpr double kPerturbHigh = 1.2;

// 打ち切る割合の上限。上位と下位が重ならないよう半分までに限る
constexpr double kMaxTruncationRatio = 0.5;

// {
//   "責務": "splitmix64: 64ビットの値を混ぜ、乱数の初期値の派生に使える値を作る",
//   "処理": "1: 黄金比の定数を加える 2: 上位ビットと乗算で2回混ぜる",
//   "引数": "value: 混ぜる値",
//   "戻り値": "mixed: 混ぜた値"
// }
std::uint64_t splitmix64(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

// {
//   "責務": "validate_values: 学習設定の並びが空間と一致し、各値が有限で範囲内か確認する",
//   "処理": "1: 個数を比べる 2: 項目ごとに名前と順序を比べる 3: 値が有限で範囲内かを検査する",
//   "引数": "values: 検査する学習設定 space: 探索空間",
//   "戻り値": "なし",
//   "エラー": "不一致・範囲外・非有限ならinvalid_argument"
// }
void validate_values(std::span<const HyperparameterValue> values, std::span<const HyperparameterSpec> space) {
    if (values.size() != space.size())
        throw std::invalid_argument("hyperparameters must match the space size");
    for (std::size_t p = 0; p < space.size(); ++p) {
        const auto& value = values[p];
        const auto& spec = space[p];
        if (value.name != spec.name)
            throw std::invalid_argument("hyperparameter order must match the space: " + spec.name);
        if (!std::isfinite(value.value) || value.value < spec.min || value.value > spec.max)
            throw std::invalid_argument("hyperparameter must be finite and inside its range: " + spec.name);
    }
}

// {
//   "責務": "validate_member: 個体の学習設定と評価値が有効か確認する",
//   "処理": "1: 学習設定を空間と照合する 2: 評価値があれば有限か検査する",
//   "引数": "member: 検査する個体 space: 探索空間",
//   "戻り値": "なし",
//   "エラー": "学習設定が不正、または評価値が非有限ならinvalid_argument"
// }
void validate_member(const Member& member, std::span<const HyperparameterSpec> space) {
    validate_values(member.hyperparameters, space);
    if (member.score && !std::isfinite(*member.score))
        throw std::invalid_argument("score must be finite: index=" + std::to_string(member.index));
}

} // namespace

void validate_space(const std::span<const HyperparameterSpec> space) {
    if (space.empty())
        throw std::invalid_argument("hyperparameter space must not be empty");
    std::set<std::string_view> names;
    for (const auto& spec : space) {
        if (spec.name.empty())
            throw std::invalid_argument("hyperparameter name must not be empty");
        if (!names.insert(spec.name).second)
            throw std::invalid_argument("hyperparameter name must be unique: " + spec.name);
        // 摂動は乗算で行うため、負の範囲と順序の逆転を拒否する
        if (!std::isfinite(spec.min) || !std::isfinite(spec.max) || spec.min < 0.0 || spec.min > spec.max)
            throw std::invalid_argument("hyperparameter range must be finite, non-negative and ordered: " + spec.name);
        // 差が無限大になる範囲は、乱数の写しで値が無限大になるため拒否する
        if (!std::isfinite(spec.max - spec.min))
            throw std::invalid_argument("hyperparameter range width must be finite: " + spec.name);
    }
}

std::vector<Member> initial_population(const std::span<const HyperparameterSpec> space, const std::size_t size,
                                       const std::uint64_t seed) {
    validate_space(space);
    if (size == 0)
        throw std::invalid_argument("population size must be at least 1");

    // 既存の乱数探索を使い、個体の学習設定を一様に抽選する（格子の分割は1とする）
    tuning::ParameterSpace parameter_space;
    parameter_space.parameters.reserve(space.size());
    for (const auto& spec : space)
        parameter_space.parameters.push_back(tuning::ParameterSpec{spec.name, spec.min, spec.max, 1});
    const auto candidates = tuning::RandomSearchStrategy{}.generate(parameter_space, size, seed);

    std::vector<Member> population;
    population.reserve(candidates.size());
    for (const auto& candidate : candidates) {
        Member member;
        member.index = candidate.index;
        member.hyperparameters.reserve(candidate.values.size());
        for (const auto& value : candidate.values)
            member.hyperparameters.push_back(HyperparameterValue{value.name, value.value});
        population.push_back(std::move(member));
    }
    return population;
}

std::vector<ExploitDecision> select_exploit_pairs(const std::span<const Member> population,
                                                  const double truncation_ratio) {
    if (!std::isfinite(truncation_ratio) || truncation_ratio < 0.0 || truncation_ratio > kMaxTruncationRatio)
        throw std::invalid_argument("truncation ratio must be within [0, 0.5]");
    for (const auto& member : population) {
        if (!member.score)
            throw std::invalid_argument("every member must be evaluated before exploit: index=" +
                                        std::to_string(member.index));
        if (!std::isfinite(*member.score))
            throw std::invalid_argument("score must be finite: index=" + std::to_string(member.index));
    }

    // 打ち切る件数は割合に従って切り捨てる
    const auto count = static_cast<std::size_t>(std::floor(static_cast<double>(population.size()) * truncation_ratio));

    // 評価の高い順に並べ、同点は並び順が先の個体を上位にする
    std::vector<std::size_t> order(population.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&population](const std::size_t a, const std::size_t b) {
        return *population[a].score > *population[b].score;
    });

    // 最も良い個体を最も悪い個体の複製元にし、件数分だけ内側へ組を作る
    std::vector<ExploitDecision> decisions;
    decisions.reserve(count);
    for (std::size_t k = 0; k < count; ++k)
        decisions.push_back(ExploitDecision{order[order.size() - 1 - k], order[k]});
    return decisions;
}

std::vector<HyperparameterValue> explore(const std::span<const HyperparameterValue> values,
                                         const std::span<const HyperparameterSpec> space, const std::uint64_t seed) {
    validate_space(space);
    validate_values(values, space);

    std::mt19937_64 engine(seed);
    std::vector<HyperparameterValue> perturbed;
    perturbed.reserve(values.size());
    for (std::size_t p = 0; p < values.size(); ++p) {
        const auto& spec = space[p];
        // 乱数の最上位ビットで倍率を選ぶ。処理系の分布実装に依存させない
        const double factor = (engine() >> 63) == 0 ? kPerturbLow : kPerturbHigh;
        const double moved = std::clamp(values[p].value * factor, spec.min, spec.max);
        perturbed.push_back(HyperparameterValue{spec.name, moved});
    }
    return perturbed;
}

GenerationStep run_generation(const std::span<const Member> population, const std::span<const HyperparameterSpec> space,
                              const double truncation_ratio, const std::uint64_t seed) {
    validate_space(space);
    if (population.empty())
        throw std::invalid_argument("population must not be empty");
    for (const auto& member : population) {
        validate_member(member, space);
        if (!member.score)
            throw std::invalid_argument("every member must be evaluated before exploit: index=" +
                                        std::to_string(member.index));
        // 複製元の重みを参照できるよう、参照が無い個体は拒否する
        if (member.checkpoint_ref.empty())
            throw std::invalid_argument("checkpoint reference must exist before exploit: index=" +
                                        std::to_string(member.index));
    }

    GenerationStep step;
    step.decisions = select_exploit_pairs(population, truncation_ratio);
    step.population.assign(population.begin(), population.end());
    for (auto& member : step.population)
        ++member.generation;

    // 複製元は入力の個体群から読み、下位個体の写しだけを書き換える
    for (std::size_t k = 0; k < step.decisions.size(); ++k) {
        const auto& decision = step.decisions[k];
        const Member& winner = population[decision.winner];
        Member& loser = step.population[decision.loser];
        loser.hyperparameters = explore(winner.hyperparameters, space, derive_seed(seed, k));
        loser.checkpoint_ref = winner.checkpoint_ref;
        // 複製した個体は再評価されるまで評価値を持たない
        loser.score = std::nullopt;
    }
    return step;
}

std::uint64_t derive_seed(const std::uint64_t base, const std::uint64_t salt) {
    return splitmix64(base ^ splitmix64(salt));
}

} // namespace kadoka::pbt
