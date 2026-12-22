#include "kadoka/rosario/insurance.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::rosario {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを検査する" },
  "処理": ["値が有限なら戻る", "非有限なら invalid_argument を送出する"],
  "引数": { "value": "検査する値", "name": "エラーに出す名前" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "値が非有限" }
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " は有限である必要があります");
}

/*
{
  "責務": { "require_unit_interval": "値が [0,1] の範囲かを検査する（NaN は拒否する）" },
  "処理": ["値が [0,1] に入れば戻る", "そうでなければ invalid_argument を送出する"],
  "引数": { "value": "検査する値", "name": "エラーに出す名前" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "値が [0,1] の外、または NaN" }
}
*/
void require_unit_interval(double value, const char* name) {
    if (!(value >= 0.0 && value <= 1.0))
        throw std::invalid_argument(std::string(name) + " は [0,1] である必要があります");
}

/*
{
  "責務": { "require_non_negative": "値が 0 以上で有限であることを検査する" },
  "処理": ["値が有限かつ 0 以上なら戻る", "そうでなければ invalid_argument を送出する"],
  "引数": { "value": "検査する値", "name": "エラーに出す名前" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "値が負、または非有限" }
}
*/
void require_non_negative(double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0)
        throw std::invalid_argument(std::string(name) + " は 0 以上である必要があります");
}

/*
{
  "責務": { "validate_config": "保険の設定の値域を検査する" },
  "処理": [
    "lambda・mu・nu が 0 以上で有限か検査する",
    "coverage_scale が正で有限か検査する",
    "cvar_alpha が (0,1] か検査する",
    "diversity_full_count が 1 以上か検査する"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": {},
  "副作用": {},
  "エラー": { "invalid_argument": "設定の値が範囲外" }
}
*/
void validate_config(const InsuranceConfig& config) {
    require_non_negative(config.lambda, "lambda");
    require_non_negative(config.mu, "mu");
    require_non_negative(config.nu, "nu");
    require_finite(config.coverage_scale, "coverage_scale");
    if (!(config.coverage_scale > 0.0))
        throw std::invalid_argument("coverage_scale は正である必要があります");
    if (!(config.cvar_alpha > 0.0 && config.cvar_alpha <= 1.0))
        throw std::invalid_argument("cvar_alpha は (0,1] である必要があります");
    if (config.diversity_full_count < 1)
        throw std::invalid_argument("diversity_full_count は 1 以上である必要があります");
}

/*
{
  "責務": { "bool_text": "真偽値を JSON の真偽値の文字列にする" },
  "処理": ["true なら \"true\"、false なら \"false\" を返す"],
  "引数": { "value": "変換する真偽値" },
  "戻り値": { "text": "JSON 用の文字列" },
  "副作用": {},
  "エラー": {}
}
*/
const char* bool_text(bool value) {
    return value ? "true" : "false";
}

} // namespace

const char* accident_type_name(AccidentType type) {
    switch (type) {
    case AccidentType::TacticalRefutation:
        return "TacticalRefutation";
    case AccidentType::MajorPieceLoss:
        return "MajorPieceLoss";
    case AccidentType::KingAttack:
        return "KingAttack";
    case AccidentType::FailedAttack:
        return "FailedAttack";
    case AccidentType::FailedSacrifice:
        return "FailedSacrifice";
    case AccidentType::PromotionFailure:
        return "PromotionFailure";
    case AccidentType::StructureCollapse:
        return "StructureCollapse";
    case AccidentType::SearchUncertainty:
        return "SearchUncertainty";
    }
    return "Unknown";
}

const char* recovery_category_name(RecoveryCategory category) {
    switch (category) {
    case RecoveryCategory::KingEscape:
        return "KingEscape";
    case RecoveryCategory::ForcingCounter:
        return "ForcingCounter";
    case RecoveryCategory::Simplification:
        return "Simplification";
    case RecoveryCategory::MaterialRecovery:
        return "MaterialRecovery";
    case RecoveryCategory::PieceRetreat:
        return "PieceRetreat";
    }
    return "Unknown";
}

double route_success_probability(const RecoveryRoute& route, double survival_floor) {
    // 入力の値域を検査する
    require_unit_interval(route.probability, "probability");
    require_unit_interval(route.confidence, "confidence");
    require_finite(route.final_value, "final_value");
    require_finite(survival_floor, "survival_floor");
    if (route.resource_id.empty())
        throw std::invalid_argument("resource_id は空にできません");
    // 復旧後の評価が生存の下限に届かないなら、復旧は成功しない
    if (route.final_value < survival_floor)
        return 0.0;
    // 見込みを確信度で割り引く（見かけの逃げ道を抑える）
    return route.probability * route.confidence;
}

double recovery_probability(const AccidentScenario& scenario) {
    // 救済資源ごとに有効な見込みの最大を残す（同じ資源の二重計上を防ぐ）
    std::map<std::string, double> best_by_resource;
    for (const RecoveryRoute& route : scenario.routes) {
        const double p = route_success_probability(route, scenario.survival_floor);
        auto [it, inserted] = best_by_resource.try_emplace(route.resource_id, p);
        if (!inserted)
            it->second = std::max(it->second, p);
    }
    // 資源は独立とみなして 1 - Π(1 - p) で合わせる
    double none_recovers = 1.0;
    for (const auto& [resource, p] : best_by_resource)
        none_recovers *= (1.0 - p);
    return std::clamp(1.0 - none_recovers, 0.0, 1.0);
}

double recovery_diversity(const AccidentScenario& scenario, const InsuranceConfig& config) {
    if (config.diversity_full_count < 1)
        throw std::invalid_argument("diversity_full_count は 1 以上である必要があります");
    // 有効な見込みが正の経路の、異なるカテゴリを数える
    std::set<RecoveryCategory> categories;
    for (const RecoveryRoute& route : scenario.routes) {
        if (route_success_probability(route, scenario.survival_floor) > 0.0)
            categories.insert(route.category);
    }
    const double ratio = static_cast<double>(categories.size()) / static_cast<double>(config.diversity_full_count);
    return std::min(1.0, ratio);
}

double final_recovered_value(const AccidentScenario& scenario) {
    require_finite(scenario.crash_value, "crash_value");
    // 有効な経路の復旧後の評価の最大を求める。無ければ事故直後の評価のまま
    bool found = false;
    double best = scenario.crash_value;
    for (const RecoveryRoute& route : scenario.routes) {
        if (route_success_probability(route, scenario.survival_floor) > 0.0) {
            best = found ? std::max(best, route.final_value) : route.final_value;
            found = true;
        }
    }
    return best;
}

AccidentCoverage evaluate_accident(const AccidentScenario& scenario, const InsuranceConfig& config) {
    require_non_negative(scenario.accident_weight, "accident_weight");
    require_finite(scenario.crash_value, "crash_value");
    require_finite(scenario.survival_floor, "survival_floor");
    validate_config(config);

    const double probability = recovery_probability(scenario);
    const double recovered = final_recovered_value(scenario);
    const double diversity = recovery_diversity(scenario, config);
    // 復旧後の評価だけを [0,1] へ正規化する（事故直後の評価は使わない）
    const double normalized = std::clamp(recovered / config.coverage_scale, 0.0, 1.0);

    AccidentCoverage result;
    result.type = scenario.type;
    result.accident_weight = scenario.accident_weight;
    result.crash_value = scenario.crash_value;
    result.recovered_value = recovered;
    result.recovery_probability = probability;
    result.diversity = diversity;
    result.coverage = probability * normalized * diversity;
    // 見込みのある経路があるのに、有効な復旧が無い場合を偽の保険とする
    bool nominal_route = false;
    for (const RecoveryRoute& route : scenario.routes) {
        if (route.probability > 0.0)
            nominal_route = true;
    }
    result.false_insurance = nominal_route && probability <= 0.0;
    return result;
}

double insurance_coverage(std::span<const AccidentCoverage> accidents, double cvar_alpha) {
    if (!(cvar_alpha > 0.0 && cvar_alpha <= 1.0))
        throw std::invalid_argument("cvar_alpha は (0,1] である必要があります");
    double total = 0.0;
    for (const AccidentCoverage& accident : accidents) {
        require_non_negative(accident.accident_weight, "accident_weight");
        total += accident.accident_weight;
    }
    if (total <= 0.0)
        return 0.0;

    // 補償の低い順に並べ、下側 cvar_alpha の質量の平均を取る
    std::vector<std::size_t> order(accidents.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&accidents](std::size_t a, std::size_t b) {
        return accidents[a].coverage < accidents[b].coverage;
    });
    double remaining = cvar_alpha;
    double weighted_sum = 0.0;
    for (std::size_t index : order) {
        if (remaining <= 0.0)
            break;
        const AccidentCoverage& accident = accidents[index];
        const double mass = std::min(accident.accident_weight / total, remaining);
        weighted_sum += mass * accident.coverage;
        remaining -= mass;
    }
    return std::clamp(weighted_sum / cvar_alpha, 0.0, 1.0);
}

double uninsured_tail(std::span<const AccidentCoverage> accidents) {
    double total = 0.0;
    double uninsured = 0.0;
    for (const AccidentCoverage& accident : accidents) {
        require_non_negative(accident.accident_weight, "accident_weight");
        total += accident.accident_weight;
        if (accident.recovery_probability <= 0.0)
            uninsured += accident.accident_weight;
    }
    if (total <= 0.0)
        return 0.0;
    return std::clamp(uninsured / total, 0.0, 1.0);
}

double insurance_premium(const PremiumInput& input) {
    require_non_negative(input.immediate_value_sacrifice, "immediate_value_sacrifice");
    require_non_negative(input.tempo_cost, "tempo_cost");
    require_non_negative(input.passive_piece_cost, "passive_piece_cost");
    require_non_negative(input.opportunity_cost, "opportunity_cost");
    return input.immediate_value_sacrifice + input.tempo_cost + input.passive_piece_cost + input.opportunity_cost;
}

double insured_score(double primary_value, double coverage, double premium, double tail,
                     const InsuranceConfig& config) {
    require_finite(primary_value, "primary_value");
    require_finite(coverage, "coverage");
    require_finite(premium, "premium");
    require_finite(tail, "tail");
    require_non_negative(config.lambda, "lambda");
    require_non_negative(config.mu, "mu");
    require_non_negative(config.nu, "nu");
    // InsuredScore = Primary + lambda × Coverage - mu × Premium - nu × UninsuredTail
    return primary_value + config.lambda * coverage - config.mu * premium - config.nu * tail;
}

std::vector<AccidentScenario> clip_accident_budget(std::span<const AccidentScenario> scenarios, std::size_t top_k) {
    if (top_k >= scenarios.size())
        return std::vector<AccidentScenario>(scenarios.begin(), scenarios.end());

    // 質量の降順に元の添字を並べ、同点は元の順序を優先する
    std::vector<std::size_t> order(scenarios.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&scenarios](std::size_t a, std::size_t b) {
        return scenarios[a].accident_weight > scenarios[b].accident_weight;
    });
    // 上位 top_k 件を元の順序に戻して返す
    std::vector<std::size_t> kept(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(top_k));
    std::sort(kept.begin(), kept.end());
    std::vector<AccidentScenario> clipped;
    clipped.reserve(kept.size());
    for (std::size_t index : kept)
        clipped.push_back(scenarios[index]);
    return clipped;
}

InsurancePolicy build_policy(std::size_t candidate_index, double primary_value, const PremiumInput& premium_input,
                             std::span<const AccidentScenario> scenarios, const InsuranceConfig& config) {
    validate_config(config);
    require_finite(primary_value, "primary_value");

    // 予算で事故を絞り、事故ごとに評価する
    const std::vector<AccidentScenario> clipped = clip_accident_budget(scenarios, config.accident_top_k);
    std::vector<AccidentCoverage> evaluated;
    evaluated.reserve(clipped.size());
    double total_weight = 0.0;
    for (const AccidentScenario& scenario : clipped) {
        evaluated.push_back(evaluate_accident(scenario, config));
        total_weight += scenario.accident_weight;
    }

    InsurancePolicy policy;
    policy.candidate_index = candidate_index;
    policy.primary_value = primary_value;
    // 根拠（事故の場面と正の質量）が無い時は保険を加点しない
    policy.has_accident_evidence = !evaluated.empty() && total_weight > 0.0;
    if (policy.has_accident_evidence) {
        policy.coverage = insurance_coverage(evaluated, config.cvar_alpha);
        policy.uninsured_tail = uninsured_tail(evaluated);
    }
    policy.premium = insurance_premium(premium_input);
    policy.insured_score = insured_score(primary_value, policy.coverage, policy.premium, policy.uninsured_tail, config);
    policy.accidents = std::move(evaluated);
    return policy;
}

std::optional<std::size_t> select_insured_index(std::span<const InsurancePolicy> policies) {
    if (policies.empty())
        return std::nullopt;
    for (const InsurancePolicy& policy : policies)
        require_finite(policy.insured_score, "insured_score");

    // 最大の InsuredScore を選ぶ。同点は candidate_index の小さい方
    std::size_t best = 0;
    for (std::size_t i = 1; i < policies.size(); ++i) {
        const InsurancePolicy& current = policies[i];
        const InsurancePolicy& champion = policies[best];
        if (current.insured_score > champion.insured_score ||
            (current.insured_score == champion.insured_score && current.candidate_index < champion.candidate_index)) {
            best = i;
        }
    }
    return best;
}

std::string policy_to_json_line(const InsurancePolicy& policy) {
    std::ostringstream out;
    out.precision(12);
    out << R"({"schema":"rosario_policy_v0","candidate_index":)" << policy.candidate_index << R"(,"primary_value":)"
        << policy.primary_value << R"(,"premium":)" << policy.premium << R"(,"coverage":)" << policy.coverage
        << R"(,"uninsured_tail":)" << policy.uninsured_tail << R"(,"insured_score":)" << policy.insured_score
        << R"(,"has_accident_evidence":)" << bool_text(policy.has_accident_evidence) << R"(,"accidents":[)";
    for (std::size_t i = 0; i < policy.accidents.size(); ++i) {
        const AccidentCoverage& accident = policy.accidents[i];
        if (i > 0)
            out << ',';
        out << R"({"type":")" << accident_type_name(accident.type) << R"(")"
            << R"(,"accident_weight":)" << accident.accident_weight << R"(,"crash_value":)" << accident.crash_value
            << R"(,"recovered_value":)" << accident.recovered_value << R"(,"recovery_probability":)"
            << accident.recovery_probability << R"(,"diversity":)" << accident.diversity << R"(,"coverage":)"
            << accident.coverage << R"(,"false_insurance":)" << bool_text(accident.false_insurance) << '}';
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::rosario
