#include "kadoka/insurance/pure_reference.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::insurance {

namespace {

// 参照実装の尺度（1000cp = 1.0）。#388 の kBaseScaleCp と同じ桁で、統合版には依存しない。
constexpr double kReferenceScaleCp = 1000.0;
// 生還の下限（cp）。#388 の kSurvivalFloorCp と同じ値で、統合版には依存しない。
constexpr double kReferenceSurvivalFloorCp = -1000.0;
// 事故の質量の合計が1を超えてよい誤差（確率の単位）。
constexpr double kReferenceMassTolerance = 1e-9;
// 復旧経路の種類の数（RecoveryCategory の列挙数）。#388 の RecoveryResources の8種。
constexpr std::size_t kReferenceCategoryCount = 8;

/* {
  "責務": "[reference_finite: 値が有限であることを確かめる]",
  "処理": "[1: 非有限なら invalid_argument を送出する]",
  "引数": "[value: 検査する値] [name: エラー文に出す値の名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[非有限なら invalid_argument]"
} */
void reference_finite(const double value, const std::string& name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(name + " は有限である必要があります");
}

/* {
  "責務": "[reference_unit: 値が [0,1] の有限な確率かを確かめる]",
  "処理": "[1: 非有限または範囲外なら invalid_argument を送出する]",
  "引数": "[value: 検査する値] [name: エラー文に出す値の名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限なら invalid_argument]"
} */
void reference_unit(const double value, const std::string& name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(name + " は [0,1] の有限な値である必要があります");
}

/* {
  "責務": "[reference_non_negative: 値が0以上の有限な値かを確かめる]",
  "処理": "[1: 非有限または負なら invalid_argument を送出する]",
  "引数": "[value: 検査する値] [name: エラー文に出す値の名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[負または非有限なら invalid_argument]"
} */
void reference_non_negative(const double value, const std::string& name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(name + " は0以上の有限な値である必要があります");
}

/* {
  "責務": "[reference_diversity: 復旧経路の先頭 max_routes 件のうち、成功の確率が正の経路の種類の割合を求める]",
  "処理": "[1: 先頭の経路の確率を検査する] [2: 種類ごとに成功の確率が正のものを印す] [3: 印の数を max_routes で割る]",
  "引数": "[routes: 復旧経路の列] [max_routes: 復旧経路の上限（1以上）]",
  "戻り値": "[diversity: [0,1] の多様性]",
  "副作用": "[なし]",
  "エラー": "[確率が範囲外、または種類の値が範囲外なら invalid_argument]",
  "補足": "[同じ種類は1つと数える。統合版の recovery_diversity とは独立に書いた参照式]"
} */
double reference_diversity(const std::vector<RecoveryRoute>& routes, const std::size_t max_routes) {
    bool seen[kReferenceCategoryCount] = {};
    const std::size_t counted = std::min(routes.size(), max_routes);
    for (std::size_t i = 0; i < counted; ++i) {
        const RecoveryRoute& route = routes[i];
        reference_unit(route.success_probability, "success_probability");
        const auto index = static_cast<std::size_t>(route.category);
        if (index >= kReferenceCategoryCount)
            throw std::invalid_argument("RecoveryCategory の値が範囲外です");
        if (route.success_probability > 0.0)
            seen[index] = true;
    }
    std::size_t kinds = 0;
    for (const bool flag : seen)
        if (flag)
            ++kinds;
    return static_cast<double>(kinds) / static_cast<double>(max_routes);
}

/* {
  "責務": "[reference_clamp_unit: 値を [0,1] に頭打ちにする]",
  "処理": "[1: 下限0・上限1で切る]",
  "引数": "[value: 切る値]",
  "戻り値": "[clamped: [0,1] の値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
double reference_clamp_unit(const double value) {
    return std::min(std::max(value, 0.0), 1.0);
}

} // namespace

/* {
  "責務": "[pure_reference_manifest: 技法の参照実装の manifest を返す]",
  "処理": "[1: 識別子ごとに固定の manifest を返す] [2: 未知の値は拒否する]",
  "引数": "[id: 技法の識別子]",
  "戻り値": "[manifest: 参照実装の manifest（静的な領域）]",
  "副作用": "[なし]",
  "エラー": "[未知の識別子は invalid_argument]"
} */
const PureReferenceManifest& pure_reference_manifest(const PureReferenceId id) {
    static const PureReferenceManifest kManifests[] = {
        {"pure_recovery_value_v1", "rosario_recovery_value", 1, "", "build_policy, evaluate_accident", true},
        {"pure_recovery_diversity_v1", "rosario_recovery_diversity", 1, "", "build_policy, recovery_diversity", true},
        {"pure_insurance_coverage_v1", "rosario_insurance_coverage", 1, "", "build_policy, evaluate_accident", true},
        {"pure_uninsured_tail_v1", "rosario_uninsured_tail", 1, "", "build_policy, apply_budget", true},
        {"pure_insurance_premium_v1", "rosario_insurance_premium", 1, "", "build_policy, premium_total", true},
        {"pure_insured_selector_v1", "rosario_insured_selector", 1, "", "build_policy, select_insured", true},
    };
    switch (id) {
    case PureReferenceId::RecoveryValue:
    case PureReferenceId::RecoveryDiversity:
    case PureReferenceId::InsuranceCoverage:
    case PureReferenceId::UninsuredTail:
    case PureReferenceId::InsurancePremium:
    case PureReferenceId::InsuredSelector:
        return kManifests[static_cast<std::size_t>(id)];
    }
    throw std::invalid_argument("未知の PureReferenceId です");
}

/* {
  "責務": "[pure_reference_from_machine_name: 機械名から参照実装の識別子を引く]",
  "処理": "[1: 6件の機械名と文字列を比較する] [2: 一致した識別子を返し、無ければ nullopt]",
  "引数": "[machine_name: 機械名（pure_*_v1）]",
  "戻り値": "[id: 一致した識別子。無ければ nullopt]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::optional<PureReferenceId> pure_reference_from_machine_name(const std::string_view machine_name) {
    static constexpr PureReferenceId kIds[] = {
        PureReferenceId::RecoveryValue, PureReferenceId::RecoveryDiversity, PureReferenceId::InsuranceCoverage,
        PureReferenceId::UninsuredTail, PureReferenceId::InsurancePremium,  PureReferenceId::InsuredSelector,
    };
    for (const PureReferenceId id : kIds)
        if (pure_reference_manifest(id).machine_name == machine_name)
            return id;
    return std::nullopt;
}

/* {
  "責務": "[pure_reference_value: 候補手1手の入力から、技法の参照実装の値を単独の式で求める]",
  "処理": "[1: 入力・重み・上限を検査し、事故の質量の合計が1以下かを確かめる] [2: 事故ごとに多様性・生還の判定・補償・復旧幅を求め、質量で重み付けして合計する] [3: 補償外の質量は切り捨て分を含め1で頭打ちにする] [4: 保険料は内訳の合計にする] [5: 識別子に応じた値を返す。保険つき評価は基準評価＋補償の加点－保険料－補償外の減点]",
  "引数": "[id: 技法の識別子] [candidate: 候補手の入力] [weights: 保険つき評価の重み] [max_routes: 復旧経路の上限（1以上）]",
  "戻り値": "[value: 技法の値]",
  "副作用": "[なし]",
  "エラー": "[入力・重み・上限が範囲外または非有限、未知の識別子は invalid_argument]",
  "補足": "[統合版 build_policy と同じ仕様を独立に書いた。突き合わせのテストで一致を確かめる]"
} */
double pure_reference_value(const PureReferenceId id, const CandidateInput& candidate, const InsuranceWeights& weights,
                            const std::size_t max_routes) {
    (void)pure_reference_manifest(id);
    if (max_routes == 0)
        throw std::invalid_argument("max_routes は1以上である必要があります");
    reference_non_negative(weights.coverage_bonus_cp, "coverage_bonus_cp");
    reference_non_negative(weights.premium_weight, "premium_weight");
    reference_non_negative(weights.uninsured_tail_penalty_cp, "uninsured_tail_penalty_cp");
    reference_finite(candidate.primary_value, "primary_value");
    reference_unit(candidate.dropped_weight, "dropped_weight");
    reference_non_negative(candidate.premium.immediate_value_sacrifice, "immediate_value_sacrifice");
    reference_non_negative(candidate.premium.tempo_cost, "tempo_cost");
    reference_non_negative(candidate.premium.passive_piece_cost, "passive_piece_cost");
    reference_non_negative(candidate.premium.opportunity_cost, "opportunity_cost");

    double mass = candidate.dropped_weight;
    double recovery_value = 0.0;
    double diversity = 0.0;
    double coverage = 0.0;
    double uninsured = candidate.dropped_weight;
    for (const AccidentScenario& scenario : candidate.accidents) {
        reference_unit(scenario.accident_weight, "accident_weight");
        reference_finite(scenario.crash_value, "crash_value");
        reference_finite(scenario.recovered_value, "recovered_value");
        reference_unit(scenario.recovery_probability, "recovery_probability");
        reference_unit(scenario.confidence, "confidence");
        mass += scenario.accident_weight;

        const double scenario_diversity = reference_diversity(scenario.routes, max_routes);
        const bool survives = scenario.recovered_value >= kReferenceSurvivalFloorCp;
        const bool insured = scenario_diversity > 0.0 && scenario.recovery_probability > 0.0 && survives;
        const double scenario_coverage =
            insured ? scenario.confidence * scenario.recovery_probability *
                          reference_clamp_unit(std::max(scenario.recovered_value, 0.0) / kReferenceScaleCp) *
                          scenario_diversity
                    : 0.0;

        recovery_value += scenario.accident_weight * (scenario.recovered_value - scenario.crash_value);
        diversity += scenario.accident_weight * scenario_diversity;
        coverage += scenario.accident_weight * scenario_coverage;
        if (!insured)
            uninsured += scenario.accident_weight;
    }
    if (mass > 1.0 + kReferenceMassTolerance)
        throw std::invalid_argument("事故の質量の合計は1以下である必要があります");

    const double tail = std::min(uninsured, 1.0);
    const double premium = candidate.premium.immediate_value_sacrifice + candidate.premium.tempo_cost +
                           candidate.premium.passive_piece_cost + candidate.premium.opportunity_cost;
    switch (id) {
    case PureReferenceId::RecoveryValue:
        return recovery_value;
    case PureReferenceId::RecoveryDiversity:
        return diversity;
    case PureReferenceId::InsuranceCoverage:
        return coverage;
    case PureReferenceId::UninsuredTail:
        return tail;
    case PureReferenceId::InsurancePremium:
        return premium;
    case PureReferenceId::InsuredSelector:
        return candidate.primary_value + weights.coverage_bonus_cp * coverage - weights.premium_weight * premium -
               weights.uninsured_tail_penalty_cp * tail;
    }
    throw std::invalid_argument("未知の PureReferenceId です");
}

} // namespace kadoka::insurance
