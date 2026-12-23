#include "kadoka/insurance/insurance.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::insurance {

namespace {

// 許容誤差（重みの合計が1を超えるかの判定に使う）
constexpr double kTolerance = 1e-9;

/* {
  "責務": "[require_finite: 値が有限かを検証する]",
  "処理": "[1: 有限でなければ invalid_argument を送出する]",
  "引数": "[value: 検証する値] [name: 失敗時に表示する名前]",
  "戻り値": "[なし]",
  "エラー": "[非有限なら invalid_argument]",
  "副作用": "[なし]"
} */
void require_finite(double value, std::string_view name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " must be finite");
    }
}

/* {
  "責務": "[require_range: 有限な値が閉区間 [low, high] に入るかを検証する]",
  "処理": "[1: 有限かを確かめる] [2: 区間外なら invalid_argument を送出する]",
  "引数": "[value: 検証する値] [low: 下限] [high: 上限] [name: 失敗時に表示する名前]",
  "戻り値": "[なし]",
  "エラー": "[非有限または区間外なら invalid_argument]",
  "副作用": "[なし]"
} */
void require_range(double value, double low, double high, std::string_view name) {
    require_finite(value, name);
    if (value < low || value > high) {
        throw std::invalid_argument(std::string(name) + " is out of range");
    }
}

/* {
  "責務": "[validate_params: 保険評価の重みと閾値が仕様の範囲内かを検証する]",
  "処理": "[1: 重みが0以上の有限値かを見る] [2: 割合・閾値の範囲を見る] [3: 経路数が1以上かを見る]",
  "引数": "[params: 検証する重みと閾値]",
  "戻り値": "[なし]",
  "エラー": "[範囲外なら invalid_argument]",
  "副作用": "[なし]"
} */
void validate_params(const InsuranceParams& params) {
    require_range(params.lambda, 0.0, std::numeric_limits<double>::max(), "lambda");
    require_range(params.premium_weight, 0.0, std::numeric_limits<double>::max(), "premium_weight");
    require_range(params.uninsured_weight, 0.0, std::numeric_limits<double>::max(), "uninsured_weight");
    require_range(params.cvar_alpha, std::numeric_limits<double>::min(), 1.0, "cvar_alpha");
    require_range(params.value_scale, std::numeric_limits<double>::min(), std::numeric_limits<double>::max(),
                  "value_scale");
    require_finite(params.survival_floor, "survival_floor");
    require_range(params.min_viable_probability, 0.0, 1.0, "min_viable_probability");
    if (params.max_routes < 1) {
        throw std::invalid_argument("max_routes must be at least 1");
    }
}

/* {
  "責務": "[validate_accident: 事故シナリオの値が仕様の範囲内かを検証する]",
  "処理": "[1: 数値の有限性を見る] [2: 重み・確率・確からしさの範囲を見る] [3: 各経路の成功確率を見る]",
  "引数": "[accident: 検証する事故シナリオ]",
  "戻り値": "[なし]",
  "エラー": "[範囲外または非有限なら invalid_argument]",
  "副作用": "[なし]"
} */
void validate_accident(const AccidentCoverage& accident) {
    require_range(accident.accident_weight, 0.0, 1.0, "accident_weight");
    require_finite(accident.crash_value, "crash_value");
    require_finite(accident.recovered_value, "recovered_value");
    require_range(accident.policy_confidence, 0.0, 1.0, "policy_confidence");
    for (const RecoveryRoute& route : accident.routes) {
        require_range(route.success_probability, 0.0, 1.0, "success_probability");
    }
}

/* {
  "責務": "[validate_accidents: 事故シナリオの列と重みの合計（1以下）を検証する]",
  "処理": "[1: 各事故を検証する] [2: 重みの合計が1を超えないかを見る]",
  "引数": "[accidents: 事故シナリオの列]",
  "戻り値": "[なし]",
  "エラー": "[範囲外、非有限、または合計が1を超えると invalid_argument]",
  "副作用": "[なし]"
} */
void validate_accidents(std::span<const AccidentCoverage> accidents) {
    double total = 0.0;
    for (const AccidentCoverage& accident : accidents) {
        validate_accident(accident);
        total += accident.accident_weight;
    }
    if (total > 1.0 + kTolerance) {
        throw std::invalid_argument("accident weights must sum to at most 1");
    }
}

/* {
  "責務": "[clamp01: 値を [0,1] に収める]",
  "処理": "[1: 0未満は0、1超は1にする]",
  "引数": "[value: 収める値（有限）]",
  "戻り値": "[value: [0,1] の値]",
  "エラー": "[なし]",
  "副作用": "[なし]"
} */
double clamp01(double value) {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

double recovery_gain(const AccidentCoverage& accident) {
    require_finite(accident.crash_value, "crash_value");
    require_finite(accident.recovered_value, "recovered_value");
    return accident.recovered_value - accident.crash_value;
}

bool has_viable_route(const AccidentCoverage& accident, const InsuranceParams& params) {
    validate_params(params);
    validate_accident(accident);
    return std::any_of(accident.routes.begin(), accident.routes.end(), [&params](const RecoveryRoute& route) {
        return route.success_probability >= params.min_viable_probability && route.success_probability > 0.0;
    });
}

double recovery_probability(const AccidentCoverage& accident, const InsuranceParams& params) {
    validate_params(params);
    validate_accident(accident);
    double best = 0.0;
    for (const RecoveryRoute& route : accident.routes) {
        if (route.success_probability >= params.min_viable_probability && route.success_probability > 0.0) {
            best = std::max(best, route.success_probability);
        }
    }
    return best;
}

double recovery_diversity(const AccidentCoverage& accident, const InsuranceParams& params) {
    validate_params(params);
    validate_accident(accident);
    // 有効な経路の分類を重複なしで数える（同じ分類は独立とみなさない）
    std::vector<RecoveryCategory> categories;
    for (const RecoveryRoute& route : accident.routes) {
        if (route.success_probability >= params.min_viable_probability && route.success_probability > 0.0) {
            if (std::find(categories.begin(), categories.end(), route.category) == categories.end()) {
                categories.push_back(route.category);
            }
        }
    }
    const double ratio = static_cast<double>(categories.size()) / static_cast<double>(params.max_routes);
    return clamp01(ratio);
}

double accident_coverage(const AccidentCoverage& accident, const InsuranceParams& params) {
    validate_params(params);
    validate_accident(accident);
    // 復旧後の値が生存の下限を下回る事故は被覆を与えない（回復幅だけを報酬にしない）
    if (accident.recovered_value < params.survival_floor) {
        return 0.0;
    }
    const double probability = recovery_probability(accident, params);
    const double normalized_value = clamp01(accident.recovered_value / params.value_scale);
    const double diversity = recovery_diversity(accident, params);
    // 見立ての確からしさで割り引く（誤った保険 false insurance への対策）
    return probability * normalized_value * diversity * accident.policy_confidence;
}

double insurance_coverage(std::span<const AccidentCoverage> accidents, const InsuranceParams& params) {
    validate_params(params);
    validate_accidents(accidents);
    double total_weight = 0.0;
    for (const AccidentCoverage& accident : accidents) {
        total_weight += accident.accident_weight;
    }
    if (total_weight <= 0.0) {
        // 事故が無ければ被覆は0（保険の対象が無い）
        return 0.0;
    }
    // 被覆の低い順に並べ、悪い側 alpha×W の重みの平均を取る（CVaR 型）
    struct Entry {
        double weight;
        double coverage;
    };
    std::vector<Entry> entries;
    entries.reserve(accidents.size());
    for (const AccidentCoverage& accident : accidents) {
        entries.push_back({accident.accident_weight, accident_coverage(accident, params)});
    }
    std::stable_sort(entries.begin(), entries.end(),
                     [](const Entry& lhs, const Entry& rhs) { return lhs.coverage < rhs.coverage; });
    const double need = params.cvar_alpha * total_weight;
    double remaining = need;
    double sum = 0.0;
    for (const Entry& entry : entries) {
        if (remaining <= 0.0) {
            break;
        }
        const double take = std::min(entry.weight, remaining);
        sum += take * entry.coverage;
        remaining -= take;
    }
    return clamp01(sum / need);
}

double uninsured_tail(std::span<const AccidentCoverage> accidents, const InsuranceParams& params) {
    validate_params(params);
    validate_accidents(accidents);
    double tail = 0.0;
    for (const AccidentCoverage& accident : accidents) {
        if (!has_viable_route(accident, params)) {
            tail += accident.accident_weight;
        }
    }
    return clamp01(tail);
}

double insurance_premium(const PremiumInputs& premium) {
    require_range(premium.immediate_sacrifice, 0.0, std::numeric_limits<double>::max(), "immediate_sacrifice");
    require_range(premium.tempo_cost, 0.0, std::numeric_limits<double>::max(), "tempo_cost");
    require_range(premium.passive_piece_cost, 0.0, std::numeric_limits<double>::max(), "passive_piece_cost");
    require_range(premium.opportunity_cost, 0.0, std::numeric_limits<double>::max(), "opportunity_cost");
    return premium.immediate_sacrifice + premium.tempo_cost + premium.passive_piece_cost + premium.opportunity_cost;
}

InsuranceEvaluation evaluate_insurance(double primary_value, const PremiumInputs& premium,
                                       std::span<const AccidentCoverage> accidents, const InsuranceParams& params) {
    require_finite(primary_value, "primary_value");
    validate_params(params);
    validate_accidents(accidents);
    InsuranceEvaluation evaluation;
    evaluation.primary_value = primary_value;
    evaluation.coverage = insurance_coverage(accidents, params);
    evaluation.premium = insurance_premium(premium);
    evaluation.uninsured_tail = uninsured_tail(accidents, params);
    evaluation.insured_score = primary_value + params.lambda * evaluation.coverage -
                               params.premium_weight * evaluation.premium -
                               params.uninsured_weight * evaluation.uninsured_tail;
    return evaluation;
}

std::optional<std::size_t> select_insured(std::span<const InsuranceEvaluation> evaluations) {
    if (evaluations.empty()) {
        return std::nullopt;
    }
    std::size_t best = 0;
    for (std::size_t i = 0; i < evaluations.size(); ++i) {
        require_finite(evaluations[i].insured_score, "insured_score");
        // 厳密に大きい時だけ更新し、同点は先頭を残す
        if (evaluations[i].insured_score > evaluations[best].insured_score) {
            best = i;
        }
    }
    return best;
}

} // namespace kadoka::insurance
