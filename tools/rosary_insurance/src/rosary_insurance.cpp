#include "kadoka/insurance/rosary_insurance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kadoka::insurance {
namespace {

/*
{
  "責務": { "require": "条件が偽なら、入力が契約の範囲外であることを例外で知らせる" },
  "引数": { "condition": "成立を期待する条件", "message": "例外の説明" },
  "例外": ["条件が偽なら std::invalid_argument"]
}
*/
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

/*
{
  "責務": { "is_finite_non_negative": "値が有限で0以上かを調べる" },
  "引数": { "value": "調べる値" },
  "戻り値": { "ok": "有限かつ0以上なら true" }
}
*/
bool is_finite_non_negative(double value) {
    return std::isfinite(value) && value >= 0.0;
}

/*
{
  "責務": { "is_unit_interval": "値が有限で0以上1以下かを調べる" },
  "引数": { "value": "調べる値" },
  "戻り値": { "ok": "0以上1以下なら true" }
}
*/
bool is_unit_interval(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": { "check_config": "保険評価の設定が範囲内かを検査する" },
  "引数": { "config": "検査する設定" },
  "処理": ["1: 正規化尺度が正の有限値か調べる", "2: 尾部の割合が (0, 1] か調べる", "3: 経路種類数が1以上か、係数が有限で0以上か調べる"],
  "例外": ["範囲外なら std::invalid_argument"]
}
*/
void check_config(const InsuranceConfig& config) {
    require(std::isfinite(config.value_scale) && config.value_scale > 0.0, "value_scale は正の有限値であること");
    require(std::isfinite(config.cvar_alpha) && config.cvar_alpha > 0.0 && config.cvar_alpha <= 1.0,
            "cvar_alpha は 0 より大きく 1 以下であること");
    require(config.max_recovery_routes >= 1, "max_recovery_routes は 1 以上であること");
    require(is_finite_non_negative(config.lambda), "lambda は 0 以上の有限値であること");
    require(is_finite_non_negative(config.mu), "mu は 0 以上の有限値であること");
    require(is_finite_non_negative(config.nu), "nu は 0 以上の有限値であること");
}

/*
{
  "責務": { "check_accident": "1つの事故の入力が範囲内かを検査する" },
  "引数": { "accident": "検査する事故" },
  "処理": ["1: 重みと事故直後の評価値を調べる", "2: 復旧確率と信頼度が 0 以上 1 以下か調べる", "3: 各経路の復旧後評価値が有限か調べる"],
  "例外": ["範囲外なら std::invalid_argument"]
}
*/
void check_accident(const AccidentCoverage& accident) {
    require(is_finite_non_negative(accident.accident_weight), "accident_weight は 0 以上の有限値であること");
    require(std::isfinite(accident.crash_value), "crash_value は有限値であること");
    require(is_unit_interval(accident.recovery_probability), "recovery_probability は 0 以上 1 以下であること");
    require(is_unit_interval(accident.confidence), "confidence は 0 以上 1 以下であること");
    for (const RecoveryRoute& route : accident.routes) {
        require(std::isfinite(route.recovered_value), "recovered_value は有限値であること");
    }
}

/*
{
  "責務": { "route_kind_bit": "復旧経路の種類を、重複を数えないためのビット位置へ変換する" },
  "引数": { "kind": "復旧経路の種類" },
  "戻り値": { "bit": "種類に対応するビットの値" }
}
*/
std::uint32_t route_kind_bit(RecoveryRouteKind kind) {
    return std::uint32_t{1} << static_cast<std::uint32_t>(kind);
}

/*
{
  "責務": { "verified_kind_mask": "検証済みの復旧経路が持つ種類を、ビットの集合として求める" },
  "引数": { "accident": "事故と復旧情報" },
  "戻り値": { "mask": "検証済みの種類のビット和" }
}
*/
std::uint32_t verified_kind_mask(const AccidentCoverage& accident) {
    std::uint32_t mask = 0;
    for (const RecoveryRoute& route : accident.routes) {
        if (route.status == RouteStatus::Verified) {
            mask |= route_kind_bit(route.kind);
        }
    }
    return mask;
}

/*
{
  "責務": { "popcount": "ビットの集合に含まれる要素の数を数える" },
  "引数": { "mask": "ビットの集合" },
  "戻り値": { "count": "立っているビットの数" }
}
*/
std::size_t popcount(std::uint32_t mask) {
    std::size_t count = 0;
    while (mask != 0) {
        mask &= mask - 1;
        ++count;
    }
    return count;
}

/*
{
  "責務": { "total_weight": "事故集合の重みの合計を求め、各重みが有効かを検査する" },
  "引数": { "accidents": "事故集合" },
  "戻り値": { "total": "重みの合計"},
  "例外": ["重みが負または有限でなければ std::invalid_argument"]
}
*/
double total_weight(const std::vector<AccidentCoverage>& accidents) {
    double total = 0.0;
    for (const AccidentCoverage& accident : accidents) {
        require(is_finite_non_negative(accident.accident_weight), "accident_weight は 0 以上の有限値であること");
        total += accident.accident_weight;
    }
    return total;
}

} /* anonymous namespace */

double recovered_value(const AccidentCoverage& accident) {
    bool found = false;
    double best = accident.crash_value;
    for (const RecoveryRoute& route : accident.routes) {
        if (route.status != RouteStatus::Verified) {
            continue;
        }
        if (!found || route.recovered_value > best) {
            best = route.recovered_value;
            found = true;
        }
    }
    return best;
}

double recovery_gain(const AccidentCoverage& accident) {
    if (verified_kind_mask(accident) == 0) {
        return 0.0;
    }
    return recovered_value(accident) - accident.crash_value;
}

std::size_t effective_route_kinds(const AccidentCoverage& accident) {
    return popcount(verified_kind_mask(accident));
}

std::size_t count_refuted_routes(const AccidentCoverage& accident) {
    return static_cast<std::size_t>(
        std::count_if(accident.routes.begin(), accident.routes.end(),
                      [](const RecoveryRoute& route) { return route.status == RouteStatus::Refuted; }));
}

double recovery_diversity(const AccidentCoverage& accident, const InsuranceConfig& config) {
    require(config.max_recovery_routes >= 1, "max_recovery_routes は 1 以上であること");
    const std::size_t kinds = effective_route_kinds(accident);
    const std::size_t capped = std::min(kinds, config.max_recovery_routes);
    return static_cast<double>(capped) / static_cast<double>(config.max_recovery_routes);
}

double accident_coverage(const AccidentCoverage& accident, const InsuranceConfig& config) {
    check_config(config);
    check_accident(accident);
    const double normalized = std::clamp(std::max(0.0, recovered_value(accident)) / config.value_scale, 0.0, 1.0);
    return accident.recovery_probability * normalized * recovery_diversity(accident, config) * accident.confidence;
}

double weighted_cvar(const std::vector<double>& values, const std::vector<double>& weights, double alpha) {
    require(values.size() == weights.size(), "values と weights は同じ長さであること");
    require(std::isfinite(alpha) && alpha > 0.0 && alpha <= 1.0, "alpha は 0 より大きく 1 以下であること");
    double total = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        require(is_finite_non_negative(weights[i]), "weights は 0 以上の有限値であること");
        require(std::isfinite(values[i]), "values は有限値であること");
        total += weights[i];
    }
    if (total <= 0.0) {
        return 0.0;
    }
    std::vector<std::size_t> order(values.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&values](std::size_t lhs, std::size_t rhs) { return values[lhs] < values[rhs]; });
    /* 値の小さい方から alpha の質量を取り、取った質量で割って平均にする */
    double remaining = alpha;
    double sum = 0.0;
    for (std::size_t index : order) {
        if (remaining <= 0.0) {
            break;
        }
        const double probability = weights[index] / total;
        const double take = std::min(probability, remaining);
        sum += values[index] * take;
        remaining -= take;
    }
    const double consumed = alpha - remaining;
    if (consumed <= 0.0) {
        return 0.0;
    }
    return sum / consumed;
}

double insurance_coverage(const std::vector<AccidentCoverage>& accidents, const InsuranceConfig& config) {
    check_config(config);
    if (accidents.empty()) {
        return 0.0;
    }
    std::vector<double> values;
    std::vector<double> weights;
    values.reserve(accidents.size());
    weights.reserve(accidents.size());
    for (const AccidentCoverage& accident : accidents) {
        values.push_back(accident_coverage(accident, config));
        weights.push_back(accident.accident_weight);
    }
    return weighted_cvar(values, weights, config.cvar_alpha);
}

double uninsured_tail(const std::vector<AccidentCoverage>& accidents) {
    const double total = total_weight(accidents);
    if (total <= 0.0) {
        return 0.0;
    }
    double uninsured = 0.0;
    for (const AccidentCoverage& accident : accidents) {
        check_accident(accident);
        if (verified_kind_mask(accident) == 0) {
            uninsured += accident.accident_weight;
        }
    }
    return uninsured / total;
}

double insurance_premium(const PremiumCost& cost) {
    require(is_finite_non_negative(cost.immediate_value_sacrifice),
            "immediate_value_sacrifice は 0 以上の有限値であること");
    require(is_finite_non_negative(cost.tempo_cost), "tempo_cost は 0 以上の有限値であること");
    require(is_finite_non_negative(cost.passive_piece_cost), "passive_piece_cost は 0 以上の有限値であること");
    require(is_finite_non_negative(cost.opportunity_cost), "opportunity_cost は 0 以上の有限値であること");
    return cost.immediate_value_sacrifice + cost.tempo_cost + cost.passive_piece_cost + cost.opportunity_cost;
}

InsurancePolicy evaluate_policy(std::size_t candidate_index, double primary_value, const PremiumCost& premium_cost,
                                std::vector<AccidentCoverage> accidents, const InsuranceConfig& config) {
    check_config(config);
    require(std::isfinite(primary_value), "primary_value は有限値であること");
    InsurancePolicy policy;
    policy.candidate_index = candidate_index;
    policy.primary_value = primary_value;
    policy.premium = insurance_premium(premium_cost);
    policy.coverage = insurance_coverage(accidents, config);
    policy.uninsured_tail = uninsured_tail(accidents);
    policy.insured_score = primary_value + config.lambda * policy.coverage - config.mu * policy.premium -
                           config.nu * policy.uninsured_tail;
    for (const AccidentCoverage& accident : accidents) {
        policy.false_insurance_count += count_refuted_routes(accident);
    }
    policy.accidents = std::move(accidents);
    return policy;
}

std::vector<AccidentCoverage> apply_accident_budget(std::vector<AccidentCoverage> accidents,
                                                    const InsuranceBudget& budget) {
    require(budget.accident_top_k >= 1, "accident_top_k は 1 以上であること");
    std::stable_sort(accidents.begin(), accidents.end(), [](const AccidentCoverage& lhs, const AccidentCoverage& rhs) {
        if (lhs.accident_weight != rhs.accident_weight) {
            return lhs.accident_weight > rhs.accident_weight;
        }
        return static_cast<std::uint8_t>(lhs.type) < static_cast<std::uint8_t>(rhs.type);
    });
    if (accidents.size() > budget.accident_top_k) {
        accidents.resize(budget.accident_top_k);
    }
    return accidents;
}

std::vector<std::size_t> select_root_candidates(const std::vector<double>& primary_values,
                                                const InsuranceBudget& budget) {
    require(budget.root_top_n >= 1, "root_top_n は 1 以上であること");
    for (double value : primary_values) {
        require(std::isfinite(value), "primary_values は有限値であること");
    }
    std::vector<std::size_t> indices(primary_values.size());
    std::iota(indices.begin(), indices.end(), std::size_t{0});
    std::stable_sort(indices.begin(), indices.end(), [&primary_values](std::size_t lhs, std::size_t rhs) {
        return primary_values[lhs] > primary_values[rhs];
    });
    if (indices.size() > budget.root_top_n) {
        indices.resize(budget.root_top_n);
    }
    return indices;
}

std::vector<InsurancePolicy> evaluate_root_candidates(const std::vector<double>& primary_values,
                                                      const std::vector<PremiumCost>& premiums,
                                                      const AccidentSource& source, const InsuranceConfig& config,
                                                      const InsuranceBudget& budget) {
    require(primary_values.size() == premiums.size(), "primary_values と premiums は同じ長さであること");
    require(static_cast<bool>(source), "source が空であってはならない");
    check_config(config);
    std::vector<std::size_t> roots = select_root_candidates(primary_values, budget);
    std::sort(roots.begin(), roots.end());
    std::vector<InsurancePolicy> policies;
    policies.reserve(roots.size());
    for (std::size_t index : roots) {
        std::vector<AccidentCoverage> accidents = apply_accident_budget(source(index), budget);
        policies.push_back(
            evaluate_policy(index, primary_values[index], premiums[index], std::move(accidents), config));
    }
    return policies;
}

std::optional<std::size_t> select_insured(const std::vector<InsurancePolicy>& policies) {
    std::optional<std::size_t> best_index;
    double best_score = 0.0;
    for (const InsurancePolicy& policy : policies) {
        const bool better = !best_index.has_value() || policy.insured_score > best_score ||
                            (policy.insured_score == best_score && policy.candidate_index < *best_index);
        if (better) {
            best_index = policy.candidate_index;
            best_score = policy.insured_score;
        }
    }
    return best_index;
}

} /* namespace kadoka::insurance */
