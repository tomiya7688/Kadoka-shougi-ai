#include "kadoka/information_gain/information_gain_priority.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::information_gain {
namespace {

/* {
  "責務": { "effective_visits": "統計の計算に使う訪問数を返す。未訪問は1として扱い、0で割らないようにする" },
  "引数": { "candidate": "候補の統計" },
  "戻り値": { "count": "1以上の訪問数" }
} */
std::size_t effective_visits(const CandidateStats& candidate) {
    return candidate.visits == 0 ? 1 : candidate.visits;
}

/* {
  "責務": { "validate_candidate": "候補の統計が計算に使える値かを検査する" },
  "引数": { "candidate": "検査する候補の統計" },
  "戻り値": { "なし": "不正なら例外を送出する" },
  "例外": { "std::invalid_argument": "平均が有限でない、分散が負か有限でない、計算費用が0以下か有限でない時" }
} */
void validate_candidate(const CandidateStats& candidate) {
    if (!std::isfinite(candidate.mean) || !std::isfinite(candidate.variance) || candidate.variance < 0.0) {
        throw std::invalid_argument("CandidateStats の平均または分散が不正です");
    }
    if (!std::isfinite(candidate.cost) || candidate.cost <= 0.0) {
        throw std::invalid_argument("CandidateStats の計算費用は0より大きい有限値にしてください");
    }
}

/* {
  "責務": { "squared_standard_error": "候補の平均の標準誤差の二乗（分散 ÷ 訪問数）を返す" },
  "引数": { "candidate": "候補の統計" },
  "戻り値": { "value": "0以上の標準誤差の二乗" }
} */
double squared_standard_error(const CandidateStats& candidate) {
    return candidate.variance / static_cast<double>(effective_visits(candidate));
}

/* {
  "責務": { "best_index_excluding": "平均が最大の候補番号を、除外する番号を避けて返す" },
  "引数": { "candidates": "候補の一覧", "skip": "除外する候補番号。空なら除外しない" },
  "戻り値": { "index": "平均最大の候補番号（同点は番号が小さい方）。対象が無ければ空" }
} */
std::optional<std::size_t> best_index_excluding(const std::vector<CandidateStats>& candidates,
                                                std::optional<std::size_t> skip) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (skip && *skip == i) {
            continue;
        }
        if (!best || candidates[i].mean > candidates[*best].mean) {
            best = i;
        }
    }
    return best;
}

/* {
  "責務": { "validate_config": "探索設定が計算に使える値かを検査する" },
  "引数": { "config": "検査する探索設定" },
  "戻り値": { "なし": "不正なら例外を送出する" },
  "例外": { "std::invalid_argument": "予算が負か有限でない、または事前分散が0以下か有限でない時" }
} */
void validate_config(const SearchConfig& config) {
    if (!std::isfinite(config.budget) || config.budget < 0.0) {
        throw std::invalid_argument("予算は0以上の有限値にしてください");
    }
    if (!std::isfinite(config.prior_variance) || config.prior_variance <= 0.0) {
        throw std::invalid_argument("事前分散は0より大きい有限値にしてください");
    }
}

} // namespace

double normal_cdf(double z) {
    return 0.5 * std::erfc(-z / std::sqrt(2.0));
}

double normal_pdf(double z) {
    constexpr double kInvSqrtTwoPi = 0.39894228040143267794;
    return kInvSqrtTwoPi * std::exp(-0.5 * z * z);
}

double reversal_probability(const CandidateStats& lhs, const CandidateStats& rhs) {
    const double spread = std::sqrt(squared_standard_error(lhs) + squared_standard_error(rhs));
    const double gap = std::abs(lhs.mean - rhs.mean);
    if (spread <= 0.0) {
        return gap > 0.0 ? 0.0 : 0.5;
    }
    return normal_cdf(-gap / spread);
}

double value_of_information(const CandidateStats& candidate, const CandidateStats& reference) {
    const auto n = static_cast<double>(effective_visits(candidate));
    const double sigma_tilde = std::sqrt(candidate.variance / (n * (n + 1.0)));
    if (sigma_tilde <= 0.0) {
        return 0.0;
    }
    const double gap = std::abs(candidate.mean - reference.mean);
    const double z = -gap / sigma_tilde;
    return sigma_tilde * (z * normal_cdf(z) + normal_pdf(z));
}

double priority_index(const CandidateStats& candidate, const CandidateStats& reference) {
    return reversal_probability(candidate, reference) * value_of_information(candidate, reference) / candidate.cost;
}

std::optional<std::size_t> select_next_candidate(const std::vector<CandidateStats>& candidates) {
    return select_next_candidate(candidates, Selection::InformationGain, false);
}

std::optional<std::size_t> select_next_candidate(const std::vector<CandidateStats>& candidates, Selection selection,
                                                 bool unvisited_first) {
    if (candidates.empty()) {
        return std::nullopt;
    }
    for (const CandidateStats& candidate : candidates) {
        validate_candidate(candidate);
    }
    if (unvisited_first) {
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (!candidates[i].exhausted && candidates[i].visits == 0) {
                return i;
            }
        }
    }
    const std::optional<std::size_t> leader = best_index_excluding(candidates, std::nullopt);
    const std::optional<std::size_t> runner_up = best_index_excluding(candidates, leader);

    std::optional<std::size_t> selected;
    double selected_priority = 0.0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].exhausted) {
            continue;
        }
        double priority = 0.0;
        if (selection == Selection::RoundRobin) {
            priority = -static_cast<double>(candidates[i].visits);
        } else if (runner_up) {
            const std::size_t reference = (i == *leader) ? *runner_up : *leader;
            priority = priority_index(candidates[i], candidates[reference]);
        }
        if (!selected || priority > selected_priority) {
            selected = i;
            selected_priority = priority;
        }
    }
    return selected;
}

SearchResult run_search(std::vector<CandidateStats> candidates, const SearchConfig& config,
                        const SampleFunction& sample) {
    validate_config(config);
    SearchResult result;
    if (candidates.empty()) {
        result.stop = StopReason::NoCandidates;
        return result;
    }
    for (const CandidateStats& candidate : candidates) {
        validate_candidate(candidate);
    }

    std::vector<double> squared_deviation_sum(candidates.size(), 0.0);
    // 分散の計算に使う平均。Backup::Minimum では候補の値と分けて持つ
    std::vector<double> running_mean;
    for (const CandidateStats& candidate : candidates) {
        running_mean.push_back(candidate.mean);
    }
    while (true) {
        if (result.expansions >= config.max_expansions) {
            result.stop = StopReason::ExpansionLimit;
            break;
        }
        const std::optional<std::size_t> selected =
            select_next_candidate(candidates, config.selection, config.unvisited_first);
        if (!selected) {
            result.stop = StopReason::AllExhausted;
            break;
        }
        const std::size_t next = *selected;
        const double cost = candidates[next].cost;
        if (result.spent_cost + cost > config.budget) {
            result.stop = StopReason::BudgetExhausted;
            break;
        }
        const std::optional<double> value = sample(next);
        if (!value) {
            result.stop = StopReason::Cancelled;
            break;
        }
        if (!std::isfinite(*value)) {
            throw std::invalid_argument("評価値は有限値にしてください");
        }

        CandidateStats& stats = candidates[next];
        const std::size_t visits = stats.visits + 1;
        const double delta = *value - running_mean[next];
        running_mean[next] += delta / static_cast<double>(visits);
        squared_deviation_sum[next] += delta * (*value - running_mean[next]);
        if (config.backup == Backup::Mean) {
            stats.mean = running_mean[next];
        } else {
            stats.mean = stats.visits == 0 ? *value : std::min(stats.mean, *value);
        }
        stats.visits = visits;
        stats.variance = (squared_deviation_sum[next] + config.prior_variance) / static_cast<double>(visits + 1);

        if (config.exhausted && config.exhausted(next)) {
            stats.exhausted = true;
            stats.variance = 0.0;
        }

        result.trace.push_back(next);
        result.expansions += 1;
        result.spent_cost += cost;
    }

    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (config.unvisited_first && candidates[i].visits == 0) {
            continue;
        }
        if (!result.best_index || candidates[i].mean > candidates[*result.best_index].mean) {
            result.best_index = i;
        }
    }
    if (result.best_index) {
        result.best_mean = candidates[*result.best_index].mean;
    }
    return result;
}

} // namespace kadoka::information_gain
