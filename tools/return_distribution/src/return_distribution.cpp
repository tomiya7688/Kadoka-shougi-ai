#include "kadoka/return_distribution/return_distribution.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kadoka::return_distribution {

namespace {

/* 確率の合計が1からずれてよい上限。倍精度の丸め誤差より十分大きく、和が1でない分布を通さない小ささにする。 */
constexpr double kSumTolerance = 1e-9;

/* {
  "責務": {"require": "条件が偽なら、理由を付けて引数エラーを送出する"},
  "処理": ["条件を確かめる", "偽なら std::invalid_argument を送出する"],
  "引数": {
    "condition": "満たすべき条件",
    "message": "条件が偽の時の理由"
  },
  "戻り値": {},
  "エラー": {"std::invalid_argument": "条件が偽"}
} */
void require(const bool condition, const char* message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/* {
  "責務": {"require_finite_weight": "危険度の好みの重みが有限かを検査する"},
  "処理": ["重みが有限かを確かめる"],
  "引数": {"preference": "検査する好み"},
  "戻り値": {},
  "エラー": {"std::invalid_argument": "重みが有限でない"}
} */
void require_preference(const RiskPreference& preference) {
    require(std::isfinite(preference.variance_weight), "危険度の好みの重みは有限な値である必要があります");
}

} /* namespace */

void validate_distribution(const ReturnDistribution& distribution) {
    require(!distribution.support.empty(), "分布の結果値は1つ以上必要です");
    require(distribution.support.size() == distribution.probabilities.size(), "結果値と確率の個数が一致しません");
    double total = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        require(std::isfinite(distribution.support[i]), "結果値は有限な値である必要があります");
        const double probability = distribution.probabilities[i];
        require(std::isfinite(probability) && probability >= 0.0, "確率は0以上の有限な値である必要があります");
        total += probability;
    }
    /* 確率の合計が1から許容誤差を超えて離れていれば、分布として扱わない。 */
    require(std::fabs(total - 1.0) <= kSumTolerance, "確率の合計は1である必要があります");
}

double mean(const ReturnDistribution& distribution) {
    validate_distribution(distribution);
    double value = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i)
        value += distribution.support[i] * distribution.probabilities[i];
    return value;
}

double variance(const ReturnDistribution& distribution) {
    const double center = mean(distribution);
    double value = 0.0;
    for (std::size_t i = 0; i < distribution.support.size(); ++i) {
        const double deviation = distribution.support[i] - center;
        value += distribution.probabilities[i] * deviation * deviation;
    }
    return value;
}

double lower_tail_mean(const ReturnDistribution& distribution, const double alpha) {
    validate_distribution(distribution);
    require(std::isfinite(alpha) && alpha > 0.0 && alpha <= 1.0,
            "alpha は0より大きく1以下の有限な値である必要があります");

    /* 結果値の小さい順（最も悪い順）に並べる。同じ値の並びは番号順のまま保つ。 */
    std::vector<std::size_t> order(distribution.support.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&distribution](const std::size_t left, const std::size_t right) {
        return distribution.support[left] < distribution.support[right];
    });

    double remaining = alpha;
    double taken_total = 0.0;
    double weighted_sum = 0.0;
    for (const std::size_t index : order) {
        if (remaining <= 0.0)
            break;
        /* この結果値から取り出す確率。残りの割合を超えない分だけ使う。 */
        const double take = std::min(distribution.probabilities[index], remaining);
        weighted_sum += take * distribution.support[index];
        taken_total += take;
        remaining -= take;
    }
    /* alpha が0より大きく、確率の合計が1なので、取り出した確率は必ず正になる。 */
    return weighted_sum / taken_total;
}

double utility(const ReturnDistribution& distribution, const RiskPreference& preference) {
    require_preference(preference);
    return mean(distribution) - preference.variance_weight * variance(distribution);
}

std::optional<std::size_t> select_by_preference(const std::span<const ReturnDistribution> candidates,
                                                const RiskPreference& preference) {
    require_preference(preference);
    std::optional<std::size_t> best;
    double best_value = 0.0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const double value = utility(candidates[i], preference);
        /* 厳密に大きい時だけ更新するので、同じ効用では番号の小さい候補が残る。 */
        if (!best || value > best_value) {
            best = i;
            best_value = value;
        }
    }
    return best;
}

OutcomeTable::OutcomeTable(std::vector<double> support, const double prior_count)
    : support_(std::move(support)), prior_count_(prior_count) {
    require(!support_.empty(), "結果値は1つ以上必要です");
    for (const double value : support_)
        require(std::isfinite(value), "結果値は有限な値である必要があります");
    require(std::isfinite(prior_count_) && prior_count_ > 0.0, "疑似回数は正の有限な値である必要があります");
}

void OutcomeTable::observe(const std::uint64_t context_id, const std::size_t outcome_index, const double weight) {
    require(outcome_index < support_.size(), "結果値の番号が範囲外です");
    require(std::isfinite(weight) && weight > 0.0, "観測重みは正の有限な値である必要があります");
    auto row = counts_.try_emplace(context_id, support_.size(), 0.0).first;
    row->second[outcome_index] += weight;
}

ReturnDistribution OutcomeTable::predict(const std::uint64_t context_id) const {
    const std::size_t size = support_.size();
    std::vector<double> weights(size, prior_count_);
    const auto row = counts_.find(context_id);
    if (row != counts_.end()) {
        for (std::size_t i = 0; i < size; ++i)
            weights[i] += row->second[i];
    }
    const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
    for (double& weight : weights)
        weight /= total;
    return ReturnDistribution{support_, std::move(weights)};
}

double OutcomeTable::observed_weight(const std::uint64_t context_id) const {
    const auto row = counts_.find(context_id);
    if (row == counts_.end())
        return 0.0;
    return std::accumulate(row->second.begin(), row->second.end(), 0.0);
}

const std::vector<double>& OutcomeTable::support() const noexcept {
    return support_;
}

} /* namespace kadoka::return_distribution */
