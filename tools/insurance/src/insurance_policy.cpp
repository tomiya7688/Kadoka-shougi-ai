#include "kadoka/insurance/insurance_policy.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace kadoka::insurance {

namespace {

// 事故の質量の合計が1を超えてよい誤差（確率の単位）。
constexpr double kMassTolerance = 1e-9;

/* {
  "責務": "[require_finite: 値が有限であることを確かめる]",
  "処理": "[1: 非有限なら invalid_argument を送出する]",
  "引数": "[value: 検査する値] [name: エラー文に出す値の名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[非有限なら invalid_argument]"
} */
void require_finite(const double value, const std::string& name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(name + " は有限の値である必要があります");
}

/* {
  "責務": "[require_unit: 値が有限で [0,1] の範囲にあることを確かめる]",
  "処理": "[1: 有限かを確かめる] [2: [0,1] の範囲かを確かめる]",
  "引数": "[value: 検査する値] [name: エラー文に出す値の名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限なら invalid_argument]"
} */
void require_unit(const double value, const std::string& name) {
    require_finite(value, name);
    if (value < 0.0 || value > 1.0)
        throw std::invalid_argument(name + " は [0,1] の範囲である必要があります");
}

/* {
  "責務": "[require_non_negative: 値が有限で 0 以上であることを確かめる]",
  "処理": "[1: 有限かを確かめる] [2: 0 以上かを確かめる]",
  "引数": "[value: 検査する値] [name: エラー文に出す値の名前]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[負または非有限なら invalid_argument]"
} */
void require_non_negative(const double value, const std::string& name) {
    require_finite(value, name);
    if (value < 0.0)
        throw std::invalid_argument(name + " は 0 以上である必要があります");
}

/* {
  "責務": "[validate_scenario: 事故シナリオの測定値が範囲内かを確かめる]",
  "処理": "[1: 質量・確率・確からしさを [0,1] で検査する] [2: 評価の値を有限で検査する] [3: 事故の種類と経路の種類を名前へ写して範囲を確かめる]",
  "引数": "[scenario: 検査する事故シナリオ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限なら invalid_argument]"
} */
void validate_scenario(const AccidentScenario& scenario) {
    (void)accident_type_name(scenario.type);
    require_unit(scenario.accident_weight, "accident_weight");
    require_finite(scenario.crash_value, "crash_value");
    require_finite(scenario.recovered_value, "recovered_value");
    require_unit(scenario.recovery_probability, "recovery_probability");
    require_unit(scenario.confidence, "confidence");
    for (const RecoveryRoute& route : scenario.routes) {
        (void)recovery_category_name(route.category);
        require_unit(route.success_probability, "success_probability");
    }
}

/* {
  "責務": "[validate_weights: 保険つき評価の重みが負でないかを確かめる]",
  "処理": "[1: 3つの重みを有限かつ0以上で検査する]",
  "引数": "[weights: 検査する重み]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[負または非有限なら invalid_argument]"
} */
void validate_weights(const InsuranceWeights& weights) {
    require_non_negative(weights.coverage_bonus_cp, "coverage_bonus_cp");
    require_non_negative(weights.premium_weight, "premium_weight");
    require_non_negative(weights.uninsured_tail_penalty_cp, "uninsured_tail_penalty_cp");
}

/* {
  "責務": "[validate_budget: 予算の件数が1以上かを確かめる]",
  "処理": "[1: 3つの件数が0なら拒否する]",
  "引数": "[budget: 検査する予算]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[件数が0なら invalid_argument]"
} */
void validate_budget(const InsuranceBudget& budget) {
    if (budget.root_top_n == 0 || budget.accident_top_k == 0 || budget.max_recovery_routes == 0)
        throw std::invalid_argument("予算の件数は1以上である必要があります");
}

/* {
  "責務": "[normalized_recovered_value: 復旧後の評価を生還の度合い [0,1] へ写す]",
  "処理": "[1: 負の値は0にする] [2: kBaseScaleCp で割る] [3: 1 で頭打ちにする]",
  "引数": "[recovered_value: 復旧後の評価（cp）]",
  "戻り値": "[normalized: [0,1] の値]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[#388 尺度は kBaseScaleCp（1000cp = 1.0）]"
} */
double normalized_recovered_value(const double recovered_value) {
    return std::clamp(std::max(recovered_value, 0.0) / kBaseScaleCp, 0.0, 1.0);
}

} // namespace

/* {
  "責務": "[accident_type_name: 事故の種類の表示用の識別子を返す]",
  "処理": "[1: 種類を名前へ写す] [2: 範囲外なら例外]",
  "引数": "[type: 事故の種類]",
  "戻り値": "[name: 英語の識別子]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
std::string_view accident_type_name(const AccidentType type) {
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
    throw std::invalid_argument("事故の種類が範囲外です");
}

/* {
  "責務": "[recovery_category_name: 復旧手段の種類の表示用の識別子を返す]",
  "処理": "[1: 種類を名前へ写す] [2: 範囲外なら例外]",
  "引数": "[category: 復旧手段の種類]",
  "戻り値": "[name: 英語の識別子]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値なら invalid_argument]"
} */
std::string_view recovery_category_name(const RecoveryCategory category) {
    switch (category) {
    case RecoveryCategory::EscapeRoutes:
        return "EscapeRoutes";
    case RecoveryCategory::Counterplay:
        return "Counterplay";
    case RecoveryCategory::Compensation:
        return "Compensation";
    case RecoveryCategory::Simplification:
        return "Simplification";
    case RecoveryCategory::MaterialRecovery:
        return "MaterialRecovery";
    case RecoveryCategory::KingShelter:
        return "KingShelter";
    case RecoveryCategory::PieceRetreat:
        return "PieceRetreat";
    case RecoveryCategory::AlternativePlan:
        return "AlternativePlan";
    }
    throw std::invalid_argument("復旧手段の種類が範囲外です");
}

/* {
  "責務": "[recovery_gain: 事故直後から復旧後までの評価の増分（復旧幅）を求める]",
  "処理": "[1: 両方が有限かを確かめる] [2: recovered - crash を返す]",
  "引数": "[crash_value: 事故直後の評価（cp）] [recovered_value: 復旧後の評価（cp）]",
  "戻り値": "[gain: 復旧幅（cp）]",
  "副作用": "[なし]",
  "エラー": "[非有限の値なら invalid_argument]"
} */
double recovery_gain(const double crash_value, const double recovered_value) {
    require_finite(crash_value, "crash_value");
    require_finite(recovered_value, "recovered_value");
    return recovered_value - crash_value;
}

/* {
  "責務": "[recovery_diversity: 使える復旧経路の種類の数を、上限で割って [0,1] の多様性にする]",
  "処理": "[1: 先頭 max_routes 件の経路の確率を検査する] [2: 確率が正の経路の種類をビットで重複なく数える] [3: 上限で割る]",
  "引数": "[routes: 事故後の復旧経路の列（先頭 max_routes 件だけを数える）] [max_routes: 経路の上限かつ正規化の分母（1以上）]",
  "戻り値": "[diversity: 多様性（[0,1]）。使える経路が無ければ 0]",
  "副作用": "[なし]",
  "エラー": "[確率が範囲外または非有限、または max_routes が 0 なら invalid_argument]",
  "補足": "[同じ種類の経路が複数あっても1種類と数える。合法手の数は数えない]"
} */
double recovery_diversity(const std::span<const RecoveryRoute> routes, const std::size_t max_routes) {
    if (max_routes == 0)
        throw std::invalid_argument("max_routes は1以上である必要があります");
    const std::size_t counted = std::min(routes.size(), max_routes);
    std::uint32_t seen = 0;
    for (std::size_t i = 0; i < counted; ++i) {
        const RecoveryRoute& route = routes[i];
        require_unit(route.success_probability, "success_probability");
        (void)recovery_category_name(route.category);
        if (route.success_probability > 0.0)
            seen |= std::uint32_t{1} << static_cast<std::uint32_t>(route.category);
    }
    const auto kinds = static_cast<std::size_t>(std::popcount(seen));
    return static_cast<double>(kinds) / static_cast<double>(max_routes);
}

/* {
  "責務": "[evaluate_accident: 1事故の補償を、復旧の確率・生還の下限・多様性・確からしさから求める]",
  "処理": "[1: 事故の値を検査する] [2: 多様性を求める] [3: 復旧幅を求める] [4: 生還の下限を満たすかを判定し、経路はあるのに下限未満なら偽の保険とする] [5: 生還なら確率・正規化した復旧後の評価・多様性・確からしさの積を補償にする]",
  "引数": "[scenario: 事故シナリオ] [max_routes: 復旧経路の上限（1以上）]",
  "戻り値": "[coverage: 1事故の補償の結果]",
  "副作用": "[なし]",
  "エラー": "[値が範囲外または非有限なら invalid_argument]",
  "補足": "[生還の下限（kSurvivalFloorCp）未満の復旧は補償0。経路が無い事故は補償0で補償外になる]"
} */
AccidentCoverage evaluate_accident(const AccidentScenario& scenario, const std::size_t max_routes) {
    validate_scenario(scenario);
    const double diversity = recovery_diversity(scenario.routes, max_routes);
    const bool survives = scenario.recovered_value >= kSurvivalFloorCp;
    const bool insured = diversity > 0.0 && scenario.recovery_probability > 0.0 && survives;

    AccidentCoverage result;
    result.type = scenario.type;
    result.accident_weight = scenario.accident_weight;
    result.recovery_gain = recovery_gain(scenario.crash_value, scenario.recovered_value);
    result.recovered_value = scenario.recovered_value;
    result.recovery_probability = scenario.recovery_probability;
    result.diversity = diversity;
    result.insured = insured;
    // 経路はあるが生還の下限を満たさない場合は、保険の見かけだけで中身の無い偽の保険とみなす。
    result.false_insurance = diversity > 0.0 && !survives;
    if (insured) {
        result.coverage = scenario.confidence * scenario.recovery_probability *
                          normalized_recovered_value(scenario.recovered_value) * diversity;
    }
    return result;
}

/* {
  "責務": "[premium_total: 保険料の内訳を合計する]",
  "処理": "[1: 各項が0以上かつ有限かを確かめる] [2: 合計を返す]",
  "引数": "[terms: 保険料の内訳]",
  "戻り値": "[premium: 保険料（cp）]",
  "副作用": "[なし]",
  "エラー": "[負の値または非有限の値があれば invalid_argument]"
} */
double premium_total(const PremiumTerms& terms) {
    require_non_negative(terms.immediate_value_sacrifice, "immediate_value_sacrifice");
    require_non_negative(terms.tempo_cost, "tempo_cost");
    require_non_negative(terms.passive_piece_cost, "passive_piece_cost");
    require_non_negative(terms.opportunity_cost, "opportunity_cost");
    return terms.immediate_value_sacrifice + terms.tempo_cost + terms.passive_piece_cost + terms.opportunity_cost;
}

/* {
  "責務": "[build_policy: 候補手1手の保険つき評価を、事故ごとの補償と保険料から組み立てる]",
  "処理": "[1: 入力と重みを検査する] [2: 事故ごとの補償を求める] [3: 事故の質量で重み付けした補償と補償外の質量（切り捨て分を含む）を合計する] [4: 基準評価＋補償の加点－保険料－補償外の減点を求める]",
  "引数": "[candidate: 候補手の入力] [weights: 保険つき評価の重み] [max_routes: 復旧経路の上限（1以上）]",
  "戻り値": "[policy: 保険つき評価の結果]",
  "副作用": "[なし]",
  "エラー": "[事故の質量の合計が1を超える、値が範囲外または非有限、重みが負などなら invalid_argument]",
  "補足": "[insured_score = primary + coverage_bonus * coverage - premium_weight * premium - uninsured_tail_penalty * uninsured_tail]"
} */
InsurancePolicy build_policy(const CandidateInput& candidate, const InsuranceWeights& weights,
                             const std::size_t max_routes) {
    validate_weights(weights);
    require_finite(candidate.primary_value, "primary_value");
    require_unit(candidate.dropped_weight, "dropped_weight");
    const double premium = premium_total(candidate.premium);

    double mass = candidate.dropped_weight;
    for (const AccidentScenario& scenario : candidate.accidents)
        mass += scenario.accident_weight;
    if (mass > 1.0 + kMassTolerance)
        throw std::invalid_argument("事故の質量の合計は1以下である必要があります");

    InsurancePolicy policy;
    policy.move_index = candidate.move_index;
    policy.primary_value = candidate.primary_value;
    policy.premium = premium;
    policy.accidents.reserve(candidate.accidents.size());
    double uninsured = candidate.dropped_weight;
    for (const AccidentScenario& scenario : candidate.accidents) {
        AccidentCoverage coverage = evaluate_accident(scenario, max_routes);
        policy.coverage += coverage.accident_weight * coverage.coverage;
        if (!coverage.insured)
            uninsured += coverage.accident_weight;
        policy.accidents.push_back(coverage);
    }
    policy.uninsured_tail = std::min(uninsured, 1.0);
    policy.insured_score = policy.primary_value + weights.coverage_bonus_cp * policy.coverage -
                           weights.premium_weight * policy.premium -
                           weights.uninsured_tail_penalty_cp * policy.uninsured_tail;
    return policy;
}

/* {
  "責務": "[apply_budget: 候補手の列を予算（上位N件・事故の上位K件）へ切り詰める]",
  "処理": "[1: 予算と入力の値を検査する] [2: 基準評価の高い順に安定して並べ、上位N件を残す] [3: 各候補の事故を質量の大きい順に上位K件へ切り、切り捨て分を dropped_weight へ足す]",
  "引数": "[candidates: 候補手の入力の列] [budget: 予算]",
  "戻り値": "[bounded: 切り詰めた候補手の入力の列]",
  "副作用": "[なし]",
  "エラー": "[予算の値が0、または入力の値が範囲外なら invalid_argument]",
  "補足": "[同点は元の順序を保つ。切り捨てた事故の質量は補償外として数える（安全側）。復旧経路の上限は evaluate_accident が max_recovery_routes で数えるため、ここでは切らない]"
} */
std::vector<CandidateInput> apply_budget(const std::span<const CandidateInput> candidates,
                                         const InsuranceBudget& budget) {
    validate_budget(budget);
    for (const CandidateInput& candidate : candidates) {
        require_finite(candidate.primary_value, "primary_value");
        require_unit(candidate.dropped_weight, "dropped_weight");
        for (const AccidentScenario& scenario : candidate.accidents)
            require_unit(scenario.accident_weight, "accident_weight");
    }

    std::vector<CandidateInput> sorted(candidates.begin(), candidates.end());
    std::stable_sort(sorted.begin(), sorted.end(), [](const CandidateInput& a, const CandidateInput& b) {
        return a.primary_value > b.primary_value;
    });
    if (sorted.size() > budget.root_top_n)
        sorted.resize(budget.root_top_n);

    for (CandidateInput& candidate : sorted) {
        auto& accidents = candidate.accidents;
        std::stable_sort(accidents.begin(), accidents.end(), [](const AccidentScenario& a, const AccidentScenario& b) {
            return a.accident_weight > b.accident_weight;
        });
        // 切り捨てた事故の質量は補償外として数える（安全側の既定値）。
        for (std::size_t i = budget.accident_top_k; i < accidents.size(); ++i)
            candidate.dropped_weight += accidents[i].accident_weight;
        if (accidents.size() > budget.accident_top_k)
            accidents.resize(budget.accident_top_k);
    }
    return sorted;
}

/* {
  "責務": "[evaluate_candidates: 予算で切り詰めた候補手ごとに保険つき評価を求める]",
  "処理": "[1: 予算と重みを検査する] [2: apply_budget で切り詰める] [3: 候補ごとに build_policy を呼ぶ]",
  "引数": "[candidates: 候補手の入力の列] [weights: 保険つき評価の重み] [budget: 予算]",
  "戻り値": "[policies: 切り詰めた候補の保険つき評価の列]",
  "副作用": "[なし]",
  "エラー": "[入力・重み・予算が不正なら invalid_argument]"
} */
std::vector<InsurancePolicy> evaluate_candidates(const std::span<const CandidateInput> candidates,
                                                 const InsuranceWeights& weights, const InsuranceBudget& budget) {
    validate_weights(weights);
    const std::vector<CandidateInput> bounded = apply_budget(candidates, budget);
    std::vector<InsurancePolicy> policies;
    policies.reserve(bounded.size());
    for (const CandidateInput& candidate : bounded)
        policies.push_back(build_policy(candidate, weights, budget.max_recovery_routes));
    return policies;
}

/* {
  "責務": "[select_insured: 保険つき評価が最大の候補手の添字を返す]",
  "処理": "[1: 空なら nullopt を返す] [2: 各 insured_score が有限かを確かめる] [3: 最大のものを選ぶ（同点は先の候補）]",
  "引数": "[policies: 保険つき評価の列]",
  "戻り値": "[index: 選んだ候補の添字（policies 内の位置）。候補が無ければ nullopt]",
  "副作用": "[なし]",
  "エラー": "[非有限の insured_score があれば invalid_argument]"
} */
std::optional<std::size_t> select_insured(const std::span<const InsurancePolicy> policies) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < policies.size(); ++i) {
        require_finite(policies[i].insured_score, "insured_score");
        if (!best || policies[i].insured_score > policies[*best].insured_score)
            best = i;
    }
    return best;
}

/* {
  "責務": "[insurance_effective: この手で保険が効いているかを判定する。RecoveryValue が無保険の値より高いときだけ真]",
  "処理": "[1: 各事故の質量と復旧幅を有限で検査する] [2: 生還した事故の質量×正の復旧幅を合計する] [3: 合計が 0 より大きければ真]",
  "引数": "[policy: 候補手の保険つき評価]",
  "戻り値": "[effective: 保険が効いていれば true]",
  "副作用": "[なし]",
  "エラー": "[事故の質量または復旧幅が非有限なら invalid_argument]"
} */
bool insurance_effective(const InsurancePolicy& policy) {
    double gained = 0.0;
    for (const AccidentCoverage& accident : policy.accidents) {
        require_finite(accident.accident_weight, "accident_weight");
        require_finite(accident.recovery_gain, "recovery_gain");
        if (accident.insured && accident.recovery_gain > 0.0)
            gained += accident.accident_weight * accident.recovery_gain;
    }
    return gained > 0.0;
}

/* {
  "責務": "[is_uninsured_accident: 1事故が UninsuredTail に該当するか（この事故だけ無保険）を判定する]",
  "処理": "[1: 質量と復旧幅を有限で検査する] [2: 質量が正で生還の補償が無ければ真]",
  "引数": "[accident: 1事故の補償の結果]",
  "戻り値": "[uninsured: UninsuredTail に該当すれば true]",
  "副作用": "[なし]",
  "エラー": "[事故の質量または復旧幅が非有限なら invalid_argument]"
} */
bool is_uninsured_accident(const AccidentCoverage& accident) {
    require_finite(accident.accident_weight, "accident_weight");
    require_finite(accident.recovery_gain, "recovery_gain");
    return accident.accident_weight > 0.0 && !accident.insured;
}

/* {
  "責務": "[is_unused_insurance: 保険を買ったが、その保険の事故が実際に発生しなかった局面かを判定する]",
  "処理": "[1: 起きた事故の種類を名前へ写して範囲を確かめる] [2: 質量が正で生還する事故があれば購入とみなす] [3: 購入があり、起きた事故が保険の事故の種類と一致しなければ真]",
  "引数": "[policy: 候補手の保険つき評価] [occurred: 実際に起きた事故の種類（起きなければ nullopt）]",
  "戻り値": "[unused: 保険を買ったが使われなかった局面なら true]",
  "副作用": "[なし]",
  "エラー": "[事故の種類が範囲外、または事故の質量・復旧幅が非有限なら invalid_argument]"
} */
bool is_unused_insurance(const InsurancePolicy& policy, const std::optional<AccidentType> occurred) {
    if (occurred)
        (void)accident_type_name(*occurred);
    bool bought = false;
    bool insured_occurred = false;
    for (const AccidentCoverage& accident : policy.accidents) {
        require_finite(accident.accident_weight, "accident_weight");
        require_finite(accident.recovery_gain, "recovery_gain");
        if (!accident.insured || accident.accident_weight <= 0.0)
            continue;
        bought = true;
        if (occurred && *occurred == accident.type)
            insured_occurred = true;
    }
    return bought && !insured_occurred;
}

} // namespace kadoka::insurance
