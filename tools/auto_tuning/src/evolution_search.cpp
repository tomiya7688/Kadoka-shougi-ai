#include "kadoka/tuning/evolution_search.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::tuning {
namespace {

/* 1/5成功則で突然変異幅を変える倍率。成功が多ければ 1/0.82 倍、少なければ 0.82 倍にする */
constexpr double kStepFactor = 0.82;

/* 1/5成功則の基準となる成功率の分子と分母（成功率が1/5より高いか低いかを整数で比べる） */
constexpr std::size_t kSuccessNumerator = 1;
constexpr std::size_t kSuccessDenominator = 5;

/* {
  "責務": "unit_interval: 乱数エンジンから[0, 1)の実数を取り出す",
  "処理": ["1: 上位53ビットを取り出す", "2: 2^-53を掛けて[0,1)の値にする"],
  "引数": {"engine": "乱数エンジン"},
  "戻り値": "0以上1未満の実数",
  "副作用": "乱数エンジンの状態を1つ進める",
  "エラー": "なし"
} */
double unit_interval(std::mt19937_64& engine) {
    /* 処理系の分布実装に依らないよう、上位53ビットから直接作る（auto_tuning.cpp と同じ方式） */
    return static_cast<double>(engine() >> 11) * 0x1.0p-53;
}

/* {
  "責務": "uniform_index: 0以上count未満の添字を一様に抽選する",
  "処理": ["1: [0,1)の実数を取る", "2: count を掛けて切り捨てる", "3: 念のため count - 1 以下に収める"],
  "引数": {"engine": "乱数エンジン", "count": "添字の個数（1以上）"},
  "戻り値": "0以上count未満の添字",
  "副作用": "乱数エンジンの状態を1つ進める",
  "エラー": "なし"
} */
std::size_t uniform_index(std::mt19937_64& engine, const std::size_t count) {
    const auto raw = static_cast<std::size_t>(unit_interval(engine) * static_cast<double>(count));
    return std::min(raw, count - 1);
}

/* {
  "責務": "gaussian: 平均0・標準偏差1の正規乱数を Box-Muller 法で1つ作る",
  "処理": ["1: 上位53ビットから(0,1]の一様乱数を作り、対数を取れるようにする", "2: もう1つの一様乱数で角度を決める", "3: Box-Muller の式で正規乱数にする"],
  "引数": {"engine": "乱数エンジン"},
  "戻り値": "正規乱数",
  "副作用": "乱数エンジンの状態を2つ進める",
  "エラー": "なし"
} */
double gaussian(std::mt19937_64& engine) {
    /* 分布の実装に依らず再現するため、標準の正規分布は使わない */
    const double u1 = static_cast<double>((engine() >> 11) + 1) * 0x1.0p-53;
    const double u2 = unit_interval(engine);
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
}

/* {
  "責務": "is_unit_positive: 突然変異幅として使える値（0より大きく1以下の有限値）か判定する",
  "処理": ["1: 有限かつ0より大きく1以下かを返す"],
  "引数": {"value": "判定する値"},
  "戻り値": "使えるなら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_unit_positive(const double value) {
    return std::isfinite(value) && value > 0.0 && value <= 1.0;
}

} /* namespace */

double combine_fitness(const FitnessComponents& components, const FitnessWeights& weights) {
    for (const double value : {components.rating, components.robustness, components.diversity}) {
        if (!std::isfinite(value) || value < 0.0 || value > 1.0)
            throw std::invalid_argument("fitness component must be finite and within [0, 1]");
    }
    for (const double weight : {weights.rating, weights.robustness, weights.diversity}) {
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("fitness weight must be finite and non-negative");
    }
    const double total = weights.rating + weights.robustness + weights.diversity;
    if (!(total > 0.0))
        throw std::invalid_argument("fitness weights must have a positive sum");

    const double weighted = components.rating * weights.rating + components.robustness * weights.robustness +
                            components.diversity * weights.diversity;
    /* 重みの合計で割るため、重みの大きさに依らず結果は0から1に収まる */
    return weighted / total;
}

double robustness_from_scores(std::span<const double> scores) {
    if (scores.empty())
        throw std::invalid_argument("robustness needs at least one score");
    for (const double score : scores) {
        if (!std::isfinite(score) || score < 0.0 || score > 1.0)
            throw std::invalid_argument("robustness score must be finite and within [0, 1]");
    }
    /* 最悪側の成績を取るため、最小値を robustness にする */
    return *std::min_element(scores.begin(), scores.end());
}

std::string_view evolution_target_name(const EvolutionTarget target) {
    switch (target) {
    case EvolutionTarget::EvaluationWeights:
        return "evaluation weights";
    case EvolutionTarget::SearchConstants:
        return "search constants";
    case EvolutionTarget::MoveOrderingWeights:
        return "move ordering weights";
    case EvolutionTarget::OrchestratorThresholds:
        return "Orchestrator thresholds";
    case EvolutionTarget::Randomizer:
        return "randomizer";
    case EvolutionTarget::OpeningSelectionMixture:
        return "opening selection mixture";
    case EvolutionTarget::SpecialistRouting:
        return "specialist routing";
    }
    throw std::invalid_argument("unknown evolution target");
}

void validate_evolution_options(const EvolutionOptions& options) {
    if (options.population_size == 0)
        throw std::invalid_argument("population_size must be at least 1");
    if (options.offspring_count == 0)
        throw std::invalid_argument("offspring_count must be at least 1");
    if (!is_unit_positive(options.initial_step) || !is_unit_positive(options.min_step) ||
        !is_unit_positive(options.max_step))
        throw std::invalid_argument("step sizes must be finite, greater than 0 and at most 1");
    if (!(options.min_step <= options.initial_step && options.initial_step <= options.max_step))
        throw std::invalid_argument("step sizes must satisfy min_step <= initial_step <= max_step");
    if (!std::isfinite(options.crossover_rate) || options.crossover_rate < 0.0 || options.crossover_rate > 1.0)
        throw std::invalid_argument("crossover_rate must be within [0, 1]");
}

EvolutionSearch::EvolutionSearch(ParameterSpace space, EvolutionOptions options, const std::uint64_t seed)
    : space_(std::move(space)), options_(options), engine_(seed), step_(options.initial_step) {
    validate_space(space_);
    validate_evolution_options(options_);
    if (space_.parameters.empty())
        throw std::invalid_argument("parameter space must have at least one parameter");
}

std::vector<CandidateConfig> EvolutionSearch::ask() {
    if (awaiting_)
        throw std::logic_error("tell must be called before the next ask");

    /* 親が無い最初の世代は個体群を作り、以降は子を作る */
    const std::size_t count = parents_.empty() ? options_.population_size : options_.offspring_count;
    pending_.clear();
    pending_.reserve(count);
    std::vector<CandidateConfig> candidates;
    candidates.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        Individual individual = make_individual(!parents_.empty());
        individual.index = next_index_;
        ++next_index_;
        candidates.push_back(to_candidate(individual));
        pending_.push_back(std::move(individual));
    }
    awaiting_ = true;
    return candidates;
}

void EvolutionSearch::tell(std::span<const ObjectiveResult> results) {
    if (!awaiting_)
        throw std::logic_error("ask must be called before tell");
    if (results.size() != pending_.size())
        throw std::invalid_argument("result count must match the asked candidates");

    /* 状態を変える前に、結果が待機中の候補と1対1に対応するかを全件確かめる */
    const std::size_t first = pending_.front().index;
    std::vector<bool> seen(pending_.size(), false);
    for (const auto& result : results) {
        if (!std::isfinite(result.objective))
            throw std::invalid_argument("objective must be finite");
        if (result.candidate_index < first || result.candidate_index - first >= pending_.size())
            throw std::invalid_argument("candidate_index is not in the asked batch");
        const std::size_t position = result.candidate_index - first;
        if (seen[position])
            throw std::invalid_argument("candidate_index must be unique");
        seen[position] = true;
    }
    for (const auto& result : results)
        pending_[result.candidate_index - first].objective = result.objective;

    /* 初回の評価は比べる親が無いので、突然変異幅は変えない */
    if (!parents_.empty()) {
        const double parent_best =
            std::max_element(parents_.begin(), parents_.end(), [](const Individual& a, const Individual& b) {
                return a.objective < b.objective;
            })->objective;
        std::size_t successes = 0;
        for (const auto& child : pending_) {
            if (child.objective > parent_best)
                ++successes;
        }
        adapt_step(successes, pending_.size());
    }

    /* 試行全体の最良は、(mu+lambda) の選抜で失われないよう別に保持する */
    for (const auto& child : pending_) {
        if (!best_ || child.objective > best_->objective)
            best_ = child;
    }

    /* 親と子を合わせ、適応度の高い順に並べて上位 population_size 個を次の親にする（同点は先に居た方を残す） */
    std::vector<Individual> merged = parents_;
    merged.insert(merged.end(), pending_.begin(), pending_.end());
    std::stable_sort(merged.begin(), merged.end(),
                     [](const Individual& a, const Individual& b) { return a.objective > b.objective; });
    if (merged.size() > options_.population_size)
        merged.resize(options_.population_size);
    parents_ = std::move(merged);

    pending_.clear();
    awaiting_ = false;
    ++generation_;
}

std::optional<EvolutionResult> EvolutionSearch::best() const {
    if (!best_)
        return std::nullopt;
    return EvolutionResult{to_candidate(*best_), best_->objective};
}

std::size_t EvolutionSearch::generation() const {
    return generation_;
}

double EvolutionSearch::step_size() const {
    return step_;
}

EvolutionSearch::Individual EvolutionSearch::make_individual(const bool parents_exist) {
    Individual individual;
    individual.genes.resize(space_.parameters.size());
    if (!parents_exist) {
        for (auto& gene : individual.genes)
            gene = unit_interval(engine_);
        return individual;
    }

    /* 2つの親を抽選し、遺伝子ごとに交叉率で第2親の値を取り、突然変異を加える */
    const std::size_t first = uniform_index(engine_, parents_.size());
    const std::size_t second = uniform_index(engine_, parents_.size());
    for (std::size_t d = 0; d < individual.genes.size(); ++d) {
        double gene = parents_[first].genes[d];
        if (unit_interval(engine_) < options_.crossover_rate)
            gene = parents_[second].genes[d];
        gene += step_ * gaussian(engine_);
        individual.genes[d] = std::clamp(gene, 0.0, 1.0);
    }
    return individual;
}

CandidateConfig EvolutionSearch::to_candidate(const Individual& individual) const {
    CandidateConfig candidate;
    candidate.index = individual.index;
    candidate.values.reserve(space_.parameters.size());
    for (std::size_t d = 0; d < space_.parameters.size(); ++d) {
        const auto& spec = space_.parameters[d];
        /* 丸めの誤差で範囲を外れないよう、範囲に収めてから返す */
        const double value = spec.min + (spec.max - spec.min) * individual.genes[d];
        candidate.values.push_back(ParameterValue{spec.name, std::clamp(value, spec.min, spec.max)});
    }
    return candidate;
}

void EvolutionSearch::adapt_step(const std::size_t successes, const std::size_t trials) {
    /* 成功率 successes/trials を 1/5 と比べる。整数の比較にして丸めの影響を避ける */
    if (kSuccessDenominator * successes > kSuccessNumerator * trials)
        step_ = std::min(step_ / kStepFactor, options_.max_step);
    else if (kSuccessDenominator * successes < kSuccessNumerator * trials)
        step_ = std::max(step_ * kStepFactor, options_.min_step);
}

} /* namespace kadoka::tuning */
