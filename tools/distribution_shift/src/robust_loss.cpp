#include "kadoka/distribution_shift/robust_loss.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::distribution_shift {
namespace {

/* {
  "責務": "確率の合計の許容誤差を表す定数",
  "補足": [
    "値は 1e-9。minimax_regret の kCountTolerance と同じ桁（Issue #287）"
  ]
} */
constexpr double kSumTolerance = 1e-9;

/* {
  "責務": {
    "require_finite_nonnegative": "値が有限かつ0以上であることを確かめる"
  },
  "処理": [
    "非有限または負ならinvalid_argumentを送出する"
  ],
  "引数": {
    "value": "検査する値",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "非有限または負ならinvalid_argument"
  ]
} */
void require_finite_nonnegative(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(message);
}

/* {
  "責務": {
    "require_distribution": "分布の確率が区分数と合わず、有効な確率分布であることを確かめる"
  },
  "処理": [
    "確率の件数が区分数と一致することを検証する",
    "各確率が有限かつ0以上であることを検証する",
    "合計が1から許容誤差以内であることを検証する"
  ],
  "引数": {
    "distribution": "検査する分布",
    "outcome_count": "表の区分数"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不備があればinvalid_argument"
  ]
} */
void require_distribution(const Distribution& distribution, std::size_t outcome_count) {
    if (distribution.probabilities.size() != outcome_count)
        throw std::invalid_argument("distribution size must equal outcome count");
    double sum = 0.0;
    for (const double probability : distribution.probabilities) {
        require_finite_nonnegative(probability, "probability must be finite and non-negative");
        sum += probability;
    }
    if (!(std::abs(sum - 1.0) <= kSumTolerance))
        throw std::invalid_argument("distribution probabilities must sum to 1");
}

} // namespace

LossTable::LossTable(std::size_t candidate_count, std::size_t outcome_count)
    : candidate_count_(candidate_count), outcome_count_(outcome_count), values_(candidate_count * outcome_count) {
    if (outcome_count == 0)
        throw std::invalid_argument("outcome count must be positive");
}

void LossTable::set_loss(std::size_t candidate, std::size_t outcome, double loss) {
    if (candidate >= candidate_count_ || outcome >= outcome_count_)
        throw std::invalid_argument("loss index out of range");
    if (!std::isfinite(loss))
        throw std::invalid_argument("loss must be finite");
    values_[candidate * outcome_count_ + outcome] = loss;
}

double LossTable::loss(std::size_t candidate, std::size_t outcome) const {
    if (candidate >= candidate_count_ || outcome >= outcome_count_)
        throw std::invalid_argument("loss index out of range");
    const auto& value = values_[candidate * outcome_count_ + outcome];
    if (!value.has_value())
        throw std::invalid_argument("loss is not set (missing values are not filled with zero)");
    return *value;
}

std::size_t LossTable::candidate_count() const {
    return candidate_count_;
}

std::size_t LossTable::outcome_count() const {
    return outcome_count_;
}

std::vector<double> expected_losses(const LossTable& table, const Distribution& distribution) {
    require_distribution(distribution, table.outcome_count());
    std::vector<double> losses(table.candidate_count(), 0.0);
    for (std::size_t candidate = 0; candidate < table.candidate_count(); ++candidate) {
        double sum = 0.0;
        for (std::size_t outcome = 0; outcome < table.outcome_count(); ++outcome)
            sum += distribution.probabilities[outcome] * table.loss(candidate, outcome);
        losses[candidate] = sum;
    }
    return losses;
}

std::vector<double> aggregate_losses(const LossTable& table, std::span<const Distribution> set, Aggregate aggregate) {
    if (set.empty())
        throw std::invalid_argument("distribution set must not be empty");
    for (const Distribution& distribution : set)
        require_finite_nonnegative(distribution.weight, "distribution weight must be finite and non-negative");

    std::vector<double> result;
    if (aggregate == Aggregate::kWorst) {
        result.assign(table.candidate_count(), -std::numeric_limits<double>::infinity());
        for (const Distribution& distribution : set) {
            const std::vector<double> losses = expected_losses(table, distribution);
            for (std::size_t candidate = 0; candidate < losses.size(); ++candidate)
                result[candidate] = std::max(result[candidate], losses[candidate]);
        }
        return result;
    }

    double total_weight = 0.0;
    for (const Distribution& distribution : set)
        total_weight += distribution.weight;
    if (!(total_weight > 0.0))
        throw std::invalid_argument("total weight must be positive for mean aggregation");

    result.assign(table.candidate_count(), 0.0);
    for (const Distribution& distribution : set) {
        const std::vector<double> losses = expected_losses(table, distribution);
        for (std::size_t candidate = 0; candidate < losses.size(); ++candidate)
            result[candidate] += distribution.weight * losses[candidate];
    }
    for (double& value : result)
        value /= total_weight;
    return result;
}

std::optional<std::size_t> select_robust(const LossTable& table, std::span<const Distribution> set,
                                         Aggregate aggregate) {
    const std::vector<double> values = aggregate_losses(table, set, aggregate);
    std::optional<std::size_t> best;
    for (std::size_t candidate = 0; candidate < values.size(); ++candidate) {
        // 同点は添字の小さい候補手を残す（厳密に小さい場合だけ入れ替える）。
        if (!best.has_value() || values[candidate] < values[*best])
            best = candidate;
    }
    return best;
}

} // namespace kadoka::distribution_shift
