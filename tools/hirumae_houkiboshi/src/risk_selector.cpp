#include "kadoka/hirumae/risk_selector.hpp"

#include "kadoka/hirumae/distribution_value.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::hirumae {

// {
//   責務: [compute_metrics の処理で使う、支持点の確率を条件に合う確率の合計へ変える],
//   処理: [1: 支持点ごとに条件を調べる] [2: 条件に合う確率を足す],
//   引数: [probs: 支持点ごとの確率] [predicate: 支持点の値を受けて条件に合うかを返す関数],
//   戻り値: [total: 条件に合う確率の合計],
//   副作用: [なし],
//   エラー: [なし]
// }
namespace {

template <typename Predicate>
double mass_where(const std::array<double, kSupportSize>& probs, Predicate predicate) {
    const auto points = support_points();
    double total = 0.0;
    for (std::size_t i = 0; i < kSupportSize; ++i) {
        if (predicate(points[i])) {
            total += probs[i];
        }
    }
    return total;
}

} // namespace

RiskMetrics compute_metrics(const std::array<double, 9>& probs) {
    const auto points = support_points();
    RiskMetrics metrics;
    for (std::size_t i = 0; i < kSupportSize; ++i) {
        metrics.expected_value += points[i] * probs[i];
    }
    for (std::size_t i = 0; i < kSupportSize; ++i) {
        const double diff = points[i] - metrics.expected_value;
        metrics.variance += probs[i] * diff * diff;
    }
    if (metrics.variance < 0.0) {
        metrics.variance = 0.0;
    }
    metrics.win_probability = mass_where(probs, [](double v) { return v > kWinThreshold; });
    metrics.comeback_probability = mass_where(probs, [](double v) { return v > 0.0; });
    metrics.downside_probability = mass_where(probs, [](double v) { return v < 0.0; });
    metrics.tail_risk = mass_where(probs, [](double v) { return v < kLossThreshold; });

    // CVaR: 最も小さい支持点から alpha の質量を取り、その平均を求める。
    double remaining = kCvarAlpha;
    double total = 0.0;
    for (std::size_t i = 0; i < kSupportSize; ++i) {
        const double take = std::min(probs[i], remaining);
        total += take * points[i];
        remaining -= take;
        if (remaining <= 1e-9) {
            break;
        }
    }
    metrics.cvar = total / kCvarAlpha;
    return metrics;
}

RiskPolicy get_policy(const std::string& name) {
    if (name == kPolicyEv) {
        return RiskPolicy{kPolicyEv, {{"expected_value", 1.0}}};
    }
    if (name == kPolicySafe) {
        return RiskPolicy{kPolicySafe,
                          {{"expected_value", 1.0}, {"cvar", 0.5}, {"variance", -0.1}, {"tail_risk", -0.2}}};
    }
    if (name == kPolicyUpside) {
        return RiskPolicy{kPolicyUpside,
                          {{"expected_value", 1.0}, {"comeback_probability", 0.3}, {"variance", 0.1}}};
    }
    throw std::invalid_argument("未定義の方針です: " + name);
}

double score_metrics(const RiskMetrics& metrics, const RiskPolicy& policy) {
    double score = 0.0;
    for (const auto& [key, weight] : policy.weights) {
        double value = 0.0;
        if (key == "expected_value") {
            value = metrics.expected_value;
        } else if (key == "cvar") {
            value = metrics.cvar;
        } else if (key == "variance") {
            value = metrics.variance;
        } else if (key == "tail_risk") {
            value = metrics.tail_risk;
        } else if (key == "comeback_probability") {
            value = metrics.comeback_probability;
        } else {
            throw std::invalid_argument("採点できない指標です: " + key);
        }
        score += weight * value;
    }
    return score;
}

std::string select_policy_name(const GameContext& context) {
    if (!(context.advantage >= -1.0 && context.advantage <= 1.0)) {
        throw std::invalid_argument("advantage は -1 以上 1 以下で指定してください");
    }
    if (context.remaining_ms < 0) {
        throw std::invalid_argument("remaining_ms は 0 以上で指定してください");
    }
    if (context.ev_only) {
        return kPolicyEv;
    }
    if (context.remaining_ms < kShortTimeMs) {
        return kPolicyEv;
    }
    if (context.advantage >= kAdvantageHigh) {
        return kPolicySafe;
    }
    if (context.advantage <= kAdvantageLow) {
        return kPolicyUpside;
    }
    return kPolicyEv;
}

SelectionResult select_root_move(const std::vector<Candidate>& candidates, const GameContext& context,
                                 const std::optional<std::string>& policy_name) {
    if (candidates.empty()) {
        throw std::invalid_argument("候補が 1 つも無いため着手を選べません");
    }
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].proven == ProvenResult::Win) {
            return SelectionResult{i, "forced", std::nullopt, "証明済みの勝ち"};
        }
    }
    std::vector<std::size_t> open;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].proven != ProvenResult::Loss) {
            open.push_back(i);
        }
    }
    if (open.empty()) {
        return SelectionResult{0, "forced", std::nullopt, "全候補が証明済みの負け"};
    }
    const std::string name = policy_name ? *policy_name : select_policy_name(context);
    const RiskPolicy policy = get_policy(name);

    std::size_t best = 0;
    double best_score = 0.0;
    for (std::size_t k = 0; k < open.size(); ++k) {
        const auto metrics = compute_metrics(candidates[open[k]].probs);
        const double score = score_metrics(metrics, policy);
        if (k == 0 || score > best_score) {
            best = k;
            best_score = score;
        }
    }
    return SelectionResult{open[best], name, best_score, "方針 " + name + " の最大点"};
}

} // namespace kadoka::hirumae
