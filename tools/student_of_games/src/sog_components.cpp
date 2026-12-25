#include "kadoka/student_of_games/sog_components.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::student_of_games {

namespace {

/* {
  "責務": { "require_finite_nonnegative": "値が0以上の有限値であることを検査する" },
  "引数": { "value": "検査する値", "name": "エラーメッセージに使う名前" },
  "エラー": { "invalid_argument": "値が負または非有限のとき" }
} */
void require_finite_nonnegative(double value, const char* name) {
    /* 負または非有限の値は、確率や重みとして意味を持たないので拒否する */
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は0以上の有限値である必要があります");
    }
}

} /* namespace */

RegretMatcher::RegretMatcher(std::size_t action_count) : regret_(action_count, 0.0), strategy_sum_(action_count, 0.0) {
    /* 行動が無いとレグレットも戦略も定義できないので拒否する */
    if (action_count == 0) {
        throw std::invalid_argument("行動数は1以上である必要があります");
    }
}

std::size_t RegretMatcher::action_count() const noexcept {
    return regret_.size();
}

std::uint64_t RegretMatcher::iterations() const noexcept {
    return iterations_;
}

std::vector<double> RegretMatcher::current_strategy() const {
    /* 正の累積レグレットだけを重みにする */
    std::vector<double> strategy(regret_.size(), 0.0);
    double total = 0.0;
    for (std::size_t i = 0; i < regret_.size(); ++i) {
        strategy[i] = std::max(regret_[i], 0.0);
        total += strategy[i];
    }
    if (total <= 0.0) {
        /* 後悔する行動が無いときは一様に選ぶ */
        const double uniform = 1.0 / static_cast<double>(regret_.size());
        std::fill(strategy.begin(), strategy.end(), uniform);
        return strategy;
    }
    for (double& p : strategy) {
        p /= total;
    }
    return strategy;
}

void RegretMatcher::accumulate(std::span<const double> action_utilities, double weight) {
    /* 途中で失敗しても状態が変わらないように、全ての検証を先に行う */
    if (action_utilities.size() != regret_.size()) {
        throw std::invalid_argument("効用の数は行動数と同じである必要があります");
    }
    for (double utility : action_utilities) {
        if (!std::isfinite(utility)) {
            throw std::invalid_argument("効用は有限値である必要があります");
        }
    }
    require_finite_nonnegative(weight, "重み");

    const std::vector<double> strategy = current_strategy();
    /* 現在の戦略での効用の期待値を求める */
    double expected = 0.0;
    for (std::size_t i = 0; i < strategy.size(); ++i) {
        expected += strategy[i] * action_utilities[i];
    }
    /* 各行動を選ばなかった後悔を、重み付きで累積する */
    for (std::size_t i = 0; i < regret_.size(); ++i) {
        regret_[i] += weight * (action_utilities[i] - expected);
        strategy_sum_[i] += weight * strategy[i];
    }
    ++iterations_;
}

std::vector<double> RegretMatcher::average_strategy() const {
    /* 戦略の累積和の合計で割って平均を出す */
    std::vector<double> average(strategy_sum_.size(), 0.0);
    double total = 0.0;
    for (double value : strategy_sum_) {
        total += value;
    }
    if (total <= 0.0) {
        /* まだ累積が無いときは一様な戦略を返す */
        const double uniform = 1.0 / static_cast<double>(strategy_sum_.size());
        std::fill(average.begin(), average.end(), uniform);
        return average;
    }
    for (std::size_t i = 0; i < average.size(); ++i) {
        average[i] = strategy_sum_[i] / total;
    }
    return average;
}

std::vector<double> update_belief(std::span<const double> prior, std::span<const double> likelihood) {
    /* 事前と尤度の対応を検証する */
    if (prior.empty() || prior.size() != likelihood.size()) {
        throw std::invalid_argument("事前と尤度は同じ長さで1以上である必要があります");
    }
    std::vector<double> posterior(prior.size(), 0.0);
    double total = 0.0;
    for (std::size_t i = 0; i < prior.size(); ++i) {
        require_finite_nonnegative(prior[i], "事前確率");
        require_finite_nonnegative(likelihood[i], "尤度");
        /* 事前確率と尤度の積を、事後の候補として作る */
        posterior[i] = prior[i] * likelihood[i];
        total += posterior[i];
    }
    /* 全状態で観測が起きえないと事後が定義できないので拒否する */
    if (total <= 0.0) {
        throw std::invalid_argument("観測と信念が矛盾するため事後を定義できません");
    }
    for (double& p : posterior) {
        p /= total;
    }
    return posterior;
}

ResultSelector::ResultSelector(std::size_t arm_count, double exploration)
    : exploration_(exploration), games_(arm_count, 0), score_sum_(arm_count, 0.0) {
    /* 候補が無い、または係数が不正なら選択できないので拒否する */
    if (arm_count == 0) {
        throw std::invalid_argument("候補数は1以上である必要があります");
    }
    require_finite_nonnegative(exploration, "探索係数");
}

std::size_t ResultSelector::select() const {
    /* 未対局の候補を、添字の小さい順に先に試す */
    for (std::size_t i = 0; i < games_.size(); ++i) {
        if (games_[i] == 0) {
            return i;
        }
    }
    /* 全候補が対局済みなら、平均結果と探索項の和で比べる */
    std::uint64_t total = 0;
    for (std::uint64_t n : games_) {
        total += n;
    }
    const double log_total = std::log(static_cast<double>(total));
    std::size_t best = 0;
    double best_score = -1.0;
    for (std::size_t i = 0; i < games_.size(); ++i) {
        const double score = mean(i) + exploration_ * std::sqrt(log_total / static_cast<double>(games_[i]));
        /* 同点は先の添字を残すため、厳密に大きい時だけ更新する */
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

void ResultSelector::record(std::size_t arm, double result) {
    /* 添字と結果を先に検証し、失敗時は状態を変えない */
    if (arm >= games_.size()) {
        throw std::out_of_range("候補の添字が範囲外です");
    }
    if (!std::isfinite(result) || result < 0.0 || result > 1.0) {
        throw std::invalid_argument("結果は0以上1以下の有限値である必要があります");
    }
    ++games_[arm];
    score_sum_[arm] += result;
}

double ResultSelector::mean(std::size_t arm) const {
    if (arm >= games_.size()) {
        throw std::out_of_range("候補の添字が範囲外です");
    }
    /* 未対局の候補の平均は0とする */
    if (games_[arm] == 0) {
        return 0.0;
    }
    return score_sum_[arm] / static_cast<double>(games_[arm]);
}

std::uint64_t ResultSelector::games(std::size_t arm) const {
    if (arm >= games_.size()) {
        throw std::out_of_range("候補の添字が範囲外です");
    }
    return games_[arm];
}

bool has_equal_budget(std::span<const std::uint64_t> used_units) noexcept {
    if (used_units.empty()) {
        return false;
    }
    /* 先頭と違う値が1つでもあれば、予算は揃っていない */
    for (std::uint64_t units : used_units) {
        if (units != used_units.front()) {
            return false;
        }
    }
    return true;
}

} /* namespace kadoka::student_of_games */
