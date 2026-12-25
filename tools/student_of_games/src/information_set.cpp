#include "kadoka/student_of_games/information_set.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::student_of_games {
namespace {

/*
{
  "責務": { "require_finite_nonnegative": "重みや尤度が全て有限かつ非負であることを確かめる" },
  "処理": ["各要素の有限性を検証する", "各要素の非負を検証する"],
  "引数": { "values": "検証する重みまたは尤度", "name": "エラー文に出す名前" },
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "invalid_argument": "非有限または負の要素がある場合" }
}
*/
void require_finite_nonnegative(std::span<const double> values, const char* name) {
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument(std::string(name) + " must be finite and non-negative");
    }
}

/*
{
  "責務": { "require_finite": "評価が全て有限であることを確かめる" },
  "処理": ["各値の有限性を検証する"],
  "引数": { "values": "検証する評価の列" },
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "invalid_argument": "非有限の値がある場合" }
}
*/
void require_finite(std::span<const double> values) {
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument("evaluation must be finite");
    }
}

/*
{
  "責務": { "sum_of": "値の合計を求める" },
  "処理": ["先頭から順に加算する"],
  "引数": { "values": "合計する値の列" },
  "戻り値": { "sum": "合計" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
double sum_of(std::span<const double> values) {
    double sum = 0.0;
    for (const double value : values)
        sum += value;
    return sum;
}

} // namespace

Belief::Belief(std::vector<double> weights) : probabilities_(std::move(weights)) {
    if (probabilities_.empty())
        throw std::invalid_argument("belief must have at least one hidden state");
    require_finite_nonnegative(probabilities_, "belief weight");
    const double total = sum_of(probabilities_);
    if (!(total > 0.0))
        throw std::invalid_argument("belief weights must have a positive sum");
    for (double& probability : probabilities_)
        probability /= total;
}

Belief Belief::uniform(const std::size_t count) {
    if (count == 0)
        throw std::invalid_argument("belief must have at least one hidden state");
    return Belief(std::vector<double>(count, 1.0));
}

Belief Belief::point(const std::size_t count, const std::size_t index) {
    if (count == 0)
        throw std::invalid_argument("belief must have at least one hidden state");
    if (index >= count)
        throw std::invalid_argument("point index is out of range");
    std::vector<double> weights(count, 0.0);
    weights[index] = 1.0;
    return Belief(std::move(weights));
}

std::size_t Belief::size() const noexcept {
    return probabilities_.size();
}

std::span<const double> Belief::probabilities() const noexcept {
    return probabilities_;
}

void Belief::update(std::span<const double> likelihoods) {
    if (likelihoods.size() != probabilities_.size())
        throw std::invalid_argument("likelihood count must match the hidden state count");
    require_finite_nonnegative(likelihoods, "likelihood");
    // 観測の起こる確率（事後の正規化定数）を先に求める
    std::vector<double> posterior(probabilities_.size());
    for (std::size_t i = 0; i < probabilities_.size(); ++i)
        posterior[i] = probabilities_[i] * likelihoods[i];
    const double evidence = sum_of(posterior);
    if (!(evidence > 0.0))
        throw std::invalid_argument("observation has zero probability under the belief");
    for (std::size_t i = 0; i < posterior.size(); ++i)
        probabilities_[i] = posterior[i] / evidence;
}

double Belief::expectation(std::span<const double> values) const {
    if (values.size() != probabilities_.size())
        throw std::invalid_argument("value count must match the hidden state count");
    require_finite(values);
    double value = 0.0;
    for (std::size_t i = 0; i < probabilities_.size(); ++i)
        value += probabilities_[i] * values[i];
    return value;
}

std::vector<double> action_values(const Belief& belief, std::span<const std::span<const double>> values_per_action) {
    std::vector<double> result;
    result.reserve(values_per_action.size());
    for (const auto& row : values_per_action)
        result.push_back(belief.expectation(row));
    return result;
}

std::optional<std::size_t> select_best_action(std::span<const double> values) {
    if (values.empty())
        return std::nullopt;
    require_finite(values);
    std::size_t best = 0;
    for (std::size_t i = 1; i < values.size(); ++i) {
        if (values[i] > values[best])
            best = i;
    }
    return best;
}

std::vector<double> regret_matching_strategy(std::span<const double> regrets) {
    require_finite(regrets);
    std::vector<double> strategy(regrets.size(), 0.0);
    if (regrets.empty())
        return strategy;
    // 正の後悔だけを取り出し、その合計を求める
    double positive_sum = 0.0;
    for (std::size_t i = 0; i < regrets.size(); ++i) {
        if (regrets[i] > 0.0) {
            strategy[i] = regrets[i];
            positive_sum += regrets[i];
        }
    }
    if (!std::isfinite(positive_sum))
        throw std::invalid_argument("positive regret sum must be finite");
    if (positive_sum > 0.0) {
        for (double& probability : strategy)
            probability /= positive_sum;
    } else {
        // 正の後悔が無い場合は一様な方策にする
        const double uniform = 1.0 / static_cast<double>(regrets.size());
        for (double& probability : strategy)
            probability = uniform;
    }
    return strategy;
}

std::optional<std::size_t> choose_action(const ActionValueSource& source, const Belief& belief) {
    const auto rows = source.evaluate(belief);
    // 表を読み取り専用の span の列にして、行ごとの列数を検証する
    std::vector<std::span<const double>> spans;
    spans.reserve(rows.size());
    for (const auto& row : rows) {
        if (row.size() != belief.size())
            throw std::invalid_argument("action row must have one value per hidden state");
        spans.emplace_back(row);
    }
    const auto values = action_values(belief, spans);
    return select_best_action(values);
}

} // namespace kadoka::student_of_games
