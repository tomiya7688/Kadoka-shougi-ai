#include "kadoka/test_time/compute_policy.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {

using kadoka::test_time::ComputeAction;
using kadoka::test_time::ComputeEnvironment;
using kadoka::test_time::ComputeState;
using kadoka::test_time::EnvironmentSet;
using kadoka::test_time::LearnedComputePolicy;

// 保存形式の版。形式を変える時は更新する
constexpr std::string_view format_tag = "kadoka-compute-policy-v1";

// 行動の並び。重みの添字と対応する
constexpr std::array<ComputeAction, 2> spending_actions{ComputeAction::deepen, ComputeAction::branch_expand};

/*
{
  "責務": "観測値を検証して回帰の特徴量にする",
  "処理": ["定数項、候補差 100/(gap+100)、確信度、確信度の変化、難しさ、残り割合、使用済み割合を並べる"],
  "引数": { "state": "観測値" },
  "戻り値": "特徴量",
  "エラー": "非有限値や範囲外は std::invalid_argument"
}
*/
LearnedComputePolicy::Weights features(const ComputeState& state) {
    const auto within = [](const double value, const double low, const double high) {
        return std::isfinite(value) && value >= low && value <= high;
    };
    if (!within(state.candidate_gap_cp, 0.0, std::numeric_limits<double>::max()) ||
        !within(state.confidence, 0.0, 1.0) || !within(state.confidence_change, -1.0, 1.0) ||
        !within(state.difficulty, 0.0, 1.0))
        throw std::invalid_argument("invalid compute state");
    const double total = static_cast<double>(state.remaining_units) + static_cast<double>(state.spent_units);
    const double remaining = total > 0.0 ? static_cast<double>(state.remaining_units) / total : 0.0;
    return {1.0,
            100.0 / (state.candidate_gap_cp + 100.0),
            state.confidence,
            state.confidence_change,
            state.difficulty,
            remaining,
            total > 0.0 ? 1.0 - remaining : 0.0};
}

/*
{
  "責務": "正定値の連立一次方程式を解く",
  "処理": ["部分ピボット付きの掃き出し法で解く"],
  "引数": { "matrix": "係数（ridge を足した正定値行列）", "vector": "右辺" },
  "戻り値": "解",
  "エラー": "解けない場合は std::invalid_argument"
}
*/
LearnedComputePolicy::Weights
solve(std::array<LearnedComputePolicy::Weights, LearnedComputePolicy::feature_count> matrix,
      LearnedComputePolicy::Weights vector) {
    constexpr std::size_t n = LearnedComputePolicy::feature_count;
    for (std::size_t column = 0; column < n; ++column) {
        std::size_t pivot = column;
        for (std::size_t row = column + 1; row < n; ++row)
            if (std::fabs(matrix[row][column]) > std::fabs(matrix[pivot][column]))
                pivot = row;
        if (!(std::fabs(matrix[pivot][column]) > 0.0))
            throw std::invalid_argument("samples cannot be fitted");
        std::swap(matrix[pivot], matrix[column]);
        std::swap(vector[pivot], vector[column]);
        for (std::size_t row = 0; row < n; ++row) {
            if (row == column)
                continue;
            const double factor = matrix[row][column] / matrix[column][column];
            for (std::size_t k = column; k < n; ++k)
                matrix[row][k] -= factor * matrix[column][k];
            vector[row] -= factor * vector[column];
        }
    }
    for (std::size_t i = 0; i < n; ++i)
        vector[i] /= matrix[i][i];
    return vector;
}

/*
{
  "責務": "評価・収集の入力を検証する",
  "処理": ["局面の有無、null、使用量を確かめる"],
  "引数": { "environments": "局面", "units": "1局面の量" },
  "戻り値": "なし",
  "エラー": "不正な入力は std::invalid_argument"
}
*/
void require_environments(const EnvironmentSet& environments, const std::uint64_t units) {
    if (environments.empty() || units == 0 || units > std::numeric_limits<std::uint64_t>::max() / environments.size() ||
        std::any_of(environments.begin(), environments.end(), [](const auto& e) { return e == nullptr; }))
        throw std::invalid_argument("environments and units_per_position must be valid");
}

/*
{
  "責務": "環境の観測値へ局面の残量と使用量を入れる",
  "引数": { "environment": "局面", "allowance": "局面の上限", "spent": "使用量" },
  "戻り値": "観測値"
}
*/
ComputeState observe_with(const ComputeEnvironment& environment, const std::uint64_t allowance,
                          const std::uint64_t spent) {
    ComputeState state = environment.observe();
    state.remaining_units = allowance - spent;
    state.spent_units = spent;
    return state;
}

/*
{
  "責務": "残量内で実行できる行動の使用量を返す",
  "引数": { "environment": "局面", "action": "行動", "remaining": "残量" },
  "戻り値": "使用量。実行できなければ std::nullopt",
  "エラー": "使用量 0 は無限反復になるため std::invalid_argument"
}
*/
std::optional<std::uint64_t> affordable(const ComputeEnvironment& environment, const ComputeAction action,
                                        const std::uint64_t remaining) {
    const auto cost = environment.cost(action);
    if (cost && *cost == 0)
        throw std::invalid_argument("action cost must be positive");
    return cost && *cost <= remaining ? cost : std::nullopt;
}

} // namespace

namespace kadoka::test_time {

// { "責務": "行動ごとにリッジ回帰を解く（宣言を参照）", "戻り値": "学習済み方策" }
LearnedComputePolicy LearnedComputePolicy::fit(const std::vector<ComputeSample>& samples, const double ridge) {
    if (samples.empty() || !std::isfinite(ridge) || ridge <= 0.0)
        throw std::invalid_argument("samples must not be empty and ridge must be positive");
    LearnedComputePolicy policy;
    std::array<std::array<Weights, feature_count>, 2> matrices{};
    std::array<Weights, 2> vectors{};
    for (const ComputeSample& sample : samples) {
        if (sample.action == ComputeAction::stop || !std::isfinite(sample.gain))
            throw std::invalid_argument("invalid sample");
        const std::size_t a = sample.action == ComputeAction::deepen ? 0 : 1;
        const Weights x = features(sample.state);
        for (std::size_t i = 0; i < feature_count; ++i) {
            vectors[a][i] += x[i] * sample.gain;
            for (std::size_t j = 0; j < feature_count; ++j)
                matrices[a][i][j] += x[i] * x[j];
        }
        policy.trained_[a] = true;
    }
    for (std::size_t a = 0; a < 2; ++a) {
        if (!policy.trained_[a])
            continue;
        for (std::size_t i = 0; i < feature_count; ++i)
            matrices[a][i][i] += ridge;
        policy.weights_[a] = solve(matrices[a], vectors[a]);
    }
    return policy;
}

// { "責務": "重みと特徴量の内積で価値を予測する（宣言を参照）", "戻り値": "予測値" }
double LearnedComputePolicy::predict_gain(const ComputeState& state, const ComputeAction action) const {
    const Weights x = features(state);
    if (action == ComputeAction::stop)
        return 0.0;
    const Weights& w = weights_[action == ComputeAction::deepen ? 0 : 1];
    double gain = 0.0;
    for (std::size_t i = 0; i < feature_count; ++i)
        gain += w[i] * x[i];
    return gain;
}

// { "責務": "純価値が最大の行動を選ぶ（宣言を参照）", "戻り値": "行動" }
ComputeAction LearnedComputePolicy::decide(const ComputeState& state, const std::uint64_t deepen_units,
                                           const std::uint64_t expand_units, const double unit_price) const {
    if (!std::isfinite(unit_price) || unit_price < 0.0)
        throw std::invalid_argument("unit_price must be finite and nonnegative");
    const std::array<std::uint64_t, 2> units{deepen_units, expand_units};
    ComputeAction best = ComputeAction::stop;
    double best_value = 0.0;
    for (std::size_t a = 0; a < 2; ++a) {
        const double value = predict_gain(state, spending_actions[a]) - unit_price * static_cast<double>(units[a]);
        if (trained_[a] && units[a] <= state.remaining_units && value > best_value) {
            best = spending_actions[a];
            best_value = value;
        }
    }
    return best;
}

// { "責務": "版と行動ごとの学習有無・重みを書き出す（宣言を参照）", "戻り値": "文字列" }
std::string LearnedComputePolicy::serialize() const {
    std::ostringstream out;
    out << format_tag << '\n' << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (std::size_t a = 0; a < 2; ++a) {
        out << (trained_[a] ? 1 : 0);
        for (const double w : weights_[a])
            out << ' ' << w;
        out << '\n';
    }
    return out.str();
}

// { "責務": "版と数値を検証して読み込む（宣言を参照）", "戻り値": "方策" }
LearnedComputePolicy LearnedComputePolicy::parse(const std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string tag;
    if (!(in >> tag) || tag != format_tag)
        throw std::invalid_argument("unknown compute policy format");
    LearnedComputePolicy policy;
    for (std::size_t a = 0; a < 2; ++a) {
        int trained = 0;
        if (!(in >> trained) || (trained != 0 && trained != 1))
            throw std::invalid_argument("invalid trained flag");
        policy.trained_[a] = trained == 1;
        for (double& w : policy.weights_[a])
            if (!(in >> w) || !std::isfinite(w))
                throw std::invalid_argument("invalid weight");
    }
    if (in >> tag)
        throw std::invalid_argument("trailing data in compute policy");
    return policy;
}

// { "責務": "各行動を複製上で試して記録する（宣言を参照）", "戻り値": "学習記録" }
std::vector<ComputeSample> collect_samples(const EnvironmentSet& environments, const std::uint64_t units_per_position) {
    require_environments(environments, units_per_position);
    std::vector<ComputeSample> samples;
    for (const auto& source : environments) {
        auto current = source->clone();
        std::uint64_t spent = 0;
        while (true) {
            const ComputeState state = observe_with(*current, units_per_position, spent);
            std::unique_ptr<ComputeEnvironment> best;
            std::uint64_t best_cost = 0;
            double best_gain = 0.0;
            for (const ComputeAction action : spending_actions) {
                const auto cost = affordable(*current, action, state.remaining_units);
                if (!cost)
                    continue;
                auto trial = current->clone();
                trial->apply(action);
                const double gain = current->regret() - trial->regret();
                samples.push_back({state, action, gain});
                if (!best || gain > best_gain) {
                    best = std::move(trial);
                    best_cost = *cost;
                    best_gain = gain;
                }
            }
            if (!best)
                break;
            current = std::move(best);
            spent += best_cost;
        }
    }
    return samples;
}

// { "責務": "固定量の deepen を評価する（宣言を参照）", "戻り値": "集計" }
RunSummary run_fixed(const EnvironmentSet& environments, const std::uint64_t units_per_position,
                     const double easy_threshold) {
    require_environments(environments, units_per_position);
    RunSummary summary;
    for (const auto& source : environments) {
        const auto environment = source->clone();
        const bool easy = environment->observe().difficulty <= easy_threshold;
        std::uint64_t spent = 0;
        while (const auto cost = affordable(*environment, ComputeAction::deepen, units_per_position - spent)) {
            environment->apply(ComputeAction::deepen);
            spent += *cost;
        }
        summary.mean_regret += environment->regret() / static_cast<double>(environments.size());
        summary.total_units += spent;
        summary.easy_units += easy ? spent : 0;
        summary.easy_positions += easy ? 1 : 0;
    }
    return summary;
}

// { "責務": "共有予算で学習方策を評価する（宣言を参照）", "戻り値": "集計" }
RunSummary run_learned(const EnvironmentSet& environments, const std::uint64_t units_per_position,
                       const LearnedComputePolicy& policy, const double unit_price, const BudgetPolicy& limits,
                       const double easy_threshold) {
    require_environments(environments, units_per_position);
    if (limits.min_units > units_per_position || limits.min_units > limits.max_units)
        throw std::invalid_argument("min_units must not exceed units_per_position or max_units");
    std::uint64_t pool = units_per_position * environments.size();
    std::size_t following = environments.size();
    RunSummary summary;
    for (const auto& source : environments) {
        --following;
        const auto environment = source->clone();
        const bool easy = environment->observe().difficulty <= easy_threshold;
        const std::uint64_t allowance = std::min(limits.max_units, pool - limits.min_units * following);
        std::uint64_t spent = 0;
        while (true) {
            const ComputeState state = observe_with(*environment, allowance, spent);
            constexpr auto unavailable = std::numeric_limits<std::uint64_t>::max();
            const auto deepen = affordable(*environment, ComputeAction::deepen, state.remaining_units);
            const auto expand = affordable(*environment, ComputeAction::branch_expand, state.remaining_units);
            const ComputeAction action =
                policy.decide(state, deepen.value_or(unavailable), expand.value_or(unavailable), unit_price);
            if (action == ComputeAction::stop)
                break;
            environment->apply(action);
            spent += action == ComputeAction::deepen ? *deepen : *expand;
        }
        pool -= spent;
        summary.mean_regret += environment->regret() / static_cast<double>(environments.size());
        summary.total_units += spent;
        summary.easy_units += easy ? spent : 0;
        summary.easy_positions += easy ? 1 : 0;
    }
    return summary;
}

// { "責務": "損失と使用量が最小の単価を選ぶ（宣言を参照）", "戻り値": "単価" }
double select_unit_price(const std::vector<double>& candidates, const EnvironmentSet& environments,
                         const std::uint64_t units_per_position, const LearnedComputePolicy& policy,
                         const BudgetPolicy& limits) {
    if (candidates.empty())
        throw std::invalid_argument("candidates must not be empty");
    std::optional<std::pair<double, std::uint64_t>> best;
    double price = 0.0;
    for (const double candidate : candidates) {
        const RunSummary run = run_learned(environments, units_per_position, policy, candidate, limits);
        const std::pair<double, std::uint64_t> key{run.mean_regret, run.total_units};
        if (!best || key < *best) {
            best = key;
            price = candidate;
        }
    }
    return price;
}

// { "責務": "Wilson 区間で得点率を判定する（宣言を参照）", "戻り値": "判定" }
MatchVerdict judge_matches(const std::uint64_t wins, const std::uint64_t draws, const std::uint64_t losses) {
    const double games = static_cast<double>(wins) + static_cast<double>(draws) + static_cast<double>(losses);
    if (games <= 0.0)
        throw std::invalid_argument("games must not be zero");
    constexpr double z = 1.959963984540054;
    const double p = (static_cast<double>(wins) + 0.5 * static_cast<double>(draws)) / games;
    const double denominator = 1.0 + z * z / games;
    const double center = (p + z * z / (2.0 * games)) / denominator;
    const double half = z * std::sqrt(p * (1.0 - p) / games + z * z / (4.0 * games * games)) / denominator;
    return {p, center - half, center + half, center - half > 0.5};
}

} // namespace kadoka::test_time
