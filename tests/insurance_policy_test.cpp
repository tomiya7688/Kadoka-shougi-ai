#include "kadoka/insurance/insurance_policy.hpp"

#include <cmath>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::insurance::AccidentCoverage;
using kadoka::insurance::AccidentScenario;
using kadoka::insurance::AccidentType;
using kadoka::insurance::CandidateInput;
using kadoka::insurance::InsuranceBudget;
using kadoka::insurance::InsurancePolicy;
using kadoka::insurance::InsuranceWeights;
using kadoka::insurance::PremiumTerms;
using kadoka::insurance::RecoveryCategory;
using kadoka::insurance::RecoveryRoute;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を報告する]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[]",
  "エラー": "[期待条件が偽ならruntime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの浮動小数が許容誤差内で等しいかを判定する]",
  "引数": "[a: 比較する値] [b: 比較する値]",
  "戻り値": "[equal: 差が1e-9以下なら true]"
} */
bool near(const double a, const double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": "[expect_invalid: 関数が invalid_argument を送出することを確かめる]",
  "処理": "[1: 関数を呼ぶ] [2: invalid_argument なら成功、それ以外や送出なしは失敗]",
  "引数": "[action: 呼び出す処理] [message: 失敗理由]",
  "戻り値": "[]"
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[route: 復旧経路を1つ作る]",
  "引数": "[category: 復旧手段の種類] [probability: 成功の確率]",
  "戻り値": "[route: 作った経路]"
} */
RecoveryRoute route(const RecoveryCategory category, const double probability) {
    RecoveryRoute result;
    result.category = category;
    result.success_probability = probability;
    return result;
}

/* {
  "責務": "[scenario: 事故シナリオを1つ作る]",
  "引数": "[type: 事故の種類] [weight: 事故の質量] [crash: 事故直後の評価] [recovered: 復旧後の評価] [probability: 復旧の確率] [routes: 復旧経路の列]",
  "戻り値": "[scenario: 作った事故シナリオ（確からしさは 1.0）]"
} */
AccidentScenario scenario(const AccidentType type, const double weight, const double crash, const double recovered,
                          const double probability, std::vector<RecoveryRoute> routes) {
    AccidentScenario result;
    result.type = type;
    result.accident_weight = weight;
    result.crash_value = crash;
    result.recovered_value = recovered;
    result.recovery_probability = probability;
    result.confidence = 1.0;
    result.routes = std::move(routes);
    return result;
}

/* {
  "責務": "[recoverable_scenario: 復旧できる事故（逃げ道と反撃の2経路、復旧後 +800cp）を作る]",
  "引数": "[weight: 事故の質量]",
  "戻り値": "[scenario: 生還できる事故シナリオ]"
} */
AccidentScenario recoverable_scenario(const double weight) {
    return scenario(AccidentType::MajorPieceLoss, weight, -4200.0, 800.0, 0.8,
                    {route(RecoveryCategory::EscapeRoutes, 0.9), route(RecoveryCategory::Counterplay, 0.7)});
}

/* {
  "責務": "[test_recovery_helpers: 復旧幅・多様性・正規化の基本値を確かめる]",
  "処理": "[1: 復旧幅を確かめる] [2: 使える経路の種類だけを数える] [3: 上限で頭打ちにする]"
} */
void test_recovery_helpers() {
    require(near(kadoka::insurance::recovery_gain(80.0, 410.0), 330.0), "復旧幅が一致しない");

    const std::vector<RecoveryRoute> routes = {
        route(RecoveryCategory::EscapeRoutes, 0.5),
        route(RecoveryCategory::EscapeRoutes, 0.3),
        route(RecoveryCategory::Counterplay, 0.4),
        route(RecoveryCategory::Compensation, 0.0),
    };
    // 同じ種類は1つと数え、確率0の経路は使えないとして数えない。上限4で割る。
    require(near(kadoka::insurance::recovery_diversity(routes), 2.0 / 4.0), "多様性が一致しない");
    require(near(kadoka::insurance::recovery_diversity({}), 0.0), "経路が無いのに多様性がある");

    // 上限を超える経路は先頭だけを数える。
    const std::vector<RecoveryRoute> many = {
        route(RecoveryCategory::EscapeRoutes, 0.1),     route(RecoveryCategory::Counterplay, 0.1),
        route(RecoveryCategory::Compensation, 0.1),     route(RecoveryCategory::Simplification, 0.1),
        route(RecoveryCategory::MaterialRecovery, 0.1),
    };
    require(near(kadoka::insurance::recovery_diversity(many, 4), 1.0), "上限で頭打ちにならない");

    expect_invalid([&] { (void)kadoka::insurance::recovery_gain(std::nan(""), 1.0); },
                   "非有限の復旧幅を拒否していない");
    expect_invalid([&] { (void)kadoka::insurance::recovery_diversity(routes, 0); }, "上限0を拒否していない");
    expect_invalid(
        [&] {
            const std::vector<RecoveryRoute> bad = {route(RecoveryCategory::EscapeRoutes, 1.5)};
            (void)kadoka::insurance::recovery_diversity(bad);
        },
        "範囲外の経路確率を拒否していない");
}

/* {
  "責務": "[test_fixture_lost_escape: 逃走路消失の固定フィクスチャ（経路が無い事故は補償外）を確かめる]",
  "処理": "[1: 経路が無い事故を評価する] [2: 補償0・補償外・偽の保険ではないことを確かめる]"
} */
void test_fixture_lost_escape() {
    const auto coverage =
        kadoka::insurance::evaluate_accident(scenario(AccidentType::KingAttack, 0.6, -3000.0, 500.0, 0.9, {}));
    require(!coverage.insured, "逃走路が無いのに保険がある");
    require(!coverage.false_insurance, "経路が無いのに偽の保険と判定した");
    require(near(coverage.coverage, 0.0), "逃走路消失の補償が0でない");
    require(near(coverage.diversity, 0.0), "逃走路消失の多様性が0でない");
}

/* {
  "責務": "[test_fixture_false_counterattack: 偽反撃の固定フィクスチャ（経路はあるが復旧後が生還の下限未満）を確かめる]",
  "処理": "[1: 経路はあるが復旧後が下限未満の事故を評価する] [2: 偽の保険として補償0・補償外にすることを確かめる]"
} */
void test_fixture_false_counterattack() {
    const auto coverage = kadoka::insurance::evaluate_accident(
        scenario(AccidentType::FailedAttack, 0.2, -500.0, -1500.0, 0.9,
                 {route(RecoveryCategory::Counterplay, 0.9), route(RecoveryCategory::MaterialRecovery, 0.8)}));
    require(coverage.false_insurance, "偽の反撃を偽の保険と判定していない");
    require(!coverage.insured, "偽の反撃を保険として数えている");
    require(near(coverage.coverage, 0.0), "偽の反撃の補償が0でない");
    require(near(coverage.recovery_gain, -1000.0), "復旧幅が一致しない");
}

/* {
  "責務": "[test_fixture_multiple_accidents: 複数事故の固定フィクスチャ（補償と補償外の質量の合計）を確かめる]",
  "処理": "[1: 生還・無保険・偽の保険の3事故を組み立てる] [2: 補償は生還の事故だけの質量の重み付け和、補償外は残りの質量とする] [3: insured_score を式どおりに確かめる]"
} */
void test_fixture_multiple_accidents() {
    CandidateInput candidate;
    candidate.move_index = 3;
    candidate.primary_value = 600.0;
    candidate.accidents = {
        recoverable_scenario(0.2),
        scenario(AccidentType::StructureCollapse, 0.1, -2000.0, -2000.0, 0.5, {}),
        scenario(AccidentType::PromotionFailure, 0.3, -800.0, -1500.0, 0.9,
                 {route(RecoveryCategory::Counterplay, 0.9)}),
    };
    const InsurancePolicy policy = kadoka::insurance::build_policy(candidate);
    // 1事故目の補償は 0.8 * 0.8 * 0.5 = 0.32。重み 0.2 を掛ける。
    require(near(policy.coverage, 0.2 * 0.32), "複数事故の補償が一致しない");
    require(near(policy.uninsured_tail, 0.1 + 0.3), "補償外の質量が一致しない");
    require(near(policy.insured_score, 600.0 + 200.0 * 0.064 - 1000.0 * 0.4), "保険つき評価が式と一致しない");
    require(policy.accidents.size() == 3, "事故の結果の数が一致しない");
    require(policy.accidents[2].false_insurance, "偽の保険が記録されていない");
}

/* {
  "責務": "[test_premium_and_policy_validation: 保険料の合計と、不正な入力・質量超過の拒否を確かめる]",
  "処理": "[1: 保険料の内訳を合計する] [2: 負の保険料・質量の超過・非有限の値を拒否する]"
} */
void test_premium_and_policy_validation() {
    PremiumTerms terms;
    terms.immediate_value_sacrifice = 30.0;
    terms.tempo_cost = 10.0;
    terms.passive_piece_cost = 5.0;
    terms.opportunity_cost = 5.0;
    require(near(kadoka::insurance::premium_total(terms), 50.0), "保険料の合計が一致しない");

    terms.tempo_cost = -1.0;
    expect_invalid([&] { (void)kadoka::insurance::premium_total(terms); }, "負の保険料を拒否していない");

    CandidateInput over;
    over.accidents = {recoverable_scenario(0.7), recoverable_scenario(0.4)};
    expect_invalid([&] { (void)kadoka::insurance::build_policy(over); }, "質量の超過を拒否していない");

    CandidateInput nan_value;
    nan_value.primary_value = std::nan("");
    expect_invalid([&] { (void)kadoka::insurance::build_policy(nan_value); }, "非有限の基準評価を拒否していない");

    InsuranceWeights bad_weights;
    bad_weights.premium_weight = -1.0;
    expect_invalid([&] { (void)kadoka::insurance::build_policy(CandidateInput{}, bad_weights); },
                   "負の重みを拒否していない");
}

/* {
  "責務": "[test_budget_bounds_candidates_and_accidents: 予算で候補・事故を切り詰め、切り捨て分を補償外に数えることを確かめる]",
  "処理": "[1: 10候補のうち上位8件だけが残ることを確かめる] [2: 6件の事故のうち上位4件だけが残り、残りの質量が補償外に入ることを確かめる] [3: 0の予算を拒否する]"
} */
void test_budget_bounds_candidates_and_accidents() {
    std::vector<CandidateInput> candidates;
    for (int i = 0; i < 10; ++i) {
        CandidateInput candidate;
        candidate.move_index = static_cast<std::size_t>(i);
        candidate.primary_value = 10.0 * i;
        candidates.push_back(candidate);
    }
    CandidateInput with_many = candidates[9];
    const std::vector<double> weights = {0.05, 0.1, 0.15, 0.2, 0.1, 0.1};
    for (std::size_t i = 0; i < weights.size(); ++i) {
        AccidentScenario s = recoverable_scenario(weights[i]);
        with_many.accidents.push_back(s);
    }
    candidates[9] = with_many;

    const std::vector<CandidateInput> bounded = kadoka::insurance::apply_budget(candidates, InsuranceBudget{});
    require(bounded.size() == 8, "候補の上位件数が一致しない");
    require(bounded.front().move_index == 9, "最も高い基準評価の候補が先頭にない");
    require(bounded.back().primary_value == 20.0, "上位8件の境界が一致しない");

    const CandidateInput& top = bounded.front();
    require(top.accidents.size() == 4, "事故の上位件数が一致しない");
    require(near(top.dropped_weight, 0.1 + 0.05), "切り捨てた事故の質量が一致しない");

    const std::vector<InsurancePolicy> policies =
        kadoka::insurance::evaluate_candidates(candidates, InsuranceWeights{}, InsuranceBudget{});
    require(near(policies.front().uninsured_tail, 0.15), "切り捨て分が補償外に入っていない");

    InsuranceBudget zero;
    zero.root_top_n = 0;
    expect_invalid([&] { (void)kadoka::insurance::apply_budget(candidates, zero); }, "件数0の予算を拒否していない");
}

/* {
  "責務": "[test_selection_prefers_insured_aggression: 保険が効く攻めの候補を選び、無保険の危険な候補は選ばないことを確かめる]",
  "処理": "[1: 保険つきの攻め（基準 800、補償あり）と安全な候補（基準 500）を比べ、攻めを選ぶ] [2: 無保険の尾部が大きい候補（基準 900）は安全な候補より下がり、安全な候補を選ぶ] [3: 空と同点の扱いを確かめる]"
} */
void test_selection_prefers_insured_aggression() {
    CandidateInput aggressive;
    aggressive.move_index = 1;
    aggressive.primary_value = 800.0;
    aggressive.premium.immediate_value_sacrifice = 30.0;
    aggressive.premium.tempo_cost = 10.0;
    aggressive.premium.passive_piece_cost = 5.0;
    aggressive.premium.opportunity_cost = 5.0;
    aggressive.accidents = {recoverable_scenario(0.2)};

    CandidateInput safe;
    safe.move_index = 2;
    safe.primary_value = 500.0;

    CandidateInput uninsured;
    uninsured.move_index = 3;
    uninsured.primary_value = 900.0;
    uninsured.accidents = {scenario(AccidentType::KingAttack, 0.6, -3000.0, -3000.0, 0.0, {})};

    const std::vector<CandidateInput> candidates = {aggressive, safe, uninsured};
    const auto policies = kadoka::insurance::evaluate_candidates(candidates);
    const auto chosen = kadoka::insurance::select_insured(policies);
    require(chosen.has_value(), "候補が選ばれない");
    require(policies[*chosen].move_index == 1, "保険つきの攻めを選んでいない");

    // 無保険の候補だけを比べると、尾部の減点により安全な候補が選ばれる。
    const std::vector<CandidateInput> only_risky = {uninsured, safe};
    const auto risky_policies = kadoka::insurance::evaluate_candidates(only_risky);
    const auto risky_choice = kadoka::insurance::select_insured(risky_policies);
    require(risky_choice.has_value() && risky_policies[*risky_choice].move_index == 2,
            "無保険の尾部を減点せず安全な候補を選んでいない");

    require(!kadoka::insurance::select_insured({}).has_value(), "空の候補なのに選ばれた");

    // 同点は先の候補を選ぶ。
    const std::vector<CandidateInput> tied = {safe, safe};
    const auto tied_policies = kadoka::insurance::evaluate_candidates(tied);
    require(kadoka::insurance::select_insured(tied_policies) == std::optional<std::size_t>{0},
            "同点で先の候補を選んでいない");
}

/* {
  "責務": "[test_judgements: GUI の保険判定と unused insurance ラベルの既定値を固定フィクスチャで確かめる]",
  "処理": "[1: 保険が効く手（生還する事故あり）で効いていると判定する] [2: 全事故が無保険の手は効いていないと判定する] [3: 復旧後が下限内で生還しても復旧幅が負なら効いていないと判定する] [4: 無保険の事故だけが尾部に該当する] [5: 購入と起きた事故の一致で unused を判定する] [6: CVaR の既定 alpha が 0.1 である]"
} */
void test_judgements() {
    // 1: 生還する事故（復旧幅 +5000）があれば保険が効いている
    const CandidateInput effective_candidate{0, 100.0, {}, {recoverable_scenario(0.3)}, 0.0};
    const InsurancePolicy effective = kadoka::insurance::build_policy(effective_candidate);
    require(kadoka::insurance::insurance_effective(effective), "生還する事故があるのに保険が効いていないと判定した");

    // 2: 復旧経路が無い事故だけなら保険は効いていない（尾部に該当する）
    const CandidateInput bare_candidate{
        1, 100.0, {}, {scenario(AccidentType::KingAttack, 0.2, -5000.0, -5000.0, 0.0, {})}, 0.0};
    const InsurancePolicy bare = kadoka::insurance::build_policy(bare_candidate);
    require(!kadoka::insurance::insurance_effective(bare), "無保険の手で保険が効いていると判定した");
    require(kadoka::insurance::is_uninsured_accident(bare.accidents[0]), "無保険の事故が尾部に該当しない");

    // 3: 生還の下限内の復旧で、復旧幅が負（crash より悪い）なら保険は効いていない
    const CandidateInput worse_candidate{
        2,
        100.0,
        {},
        {scenario(AccidentType::FailedAttack, 0.2, -800.0, -900.0, 0.9, {route(RecoveryCategory::Counterplay, 1.0)})},
        0.0};
    const InsurancePolicy worse = kadoka::insurance::build_policy(worse_candidate);
    require(worse.accidents[0].insured, "下限内の復旧が生還と見なされていない");
    require(!kadoka::insurance::insurance_effective(worse), "復旧幅が負なのに保険が効いていると判定した");

    // 4: 生還した事故は尾部に該当せず、無保険の事故だけが該当する（この事故だけ無保険）
    const CandidateInput mixed_candidate{
        3,
        100.0,
        {},
        {recoverable_scenario(0.3), scenario(AccidentType::KingAttack, 0.2, -5000.0, -5000.0, 0.0, {})},
        0.0};
    const InsurancePolicy mixed = kadoka::insurance::build_policy(mixed_candidate);
    require(!kadoka::insurance::is_uninsured_accident(mixed.accidents[0]), "生還した事故が尾部に該当した");
    require(kadoka::insurance::is_uninsured_accident(mixed.accidents[1]), "無保険の事故が尾部に該当しない");
    require(!kadoka::insurance::is_uninsured_accident(AccidentCoverage{}), "質量0の事故が尾部に該当した");

    // 5: 購入（生還する事故）があり、起きた事故がそれと一致しなければ unused
    const std::optional<AccidentType> none;
    require(kadoka::insurance::is_unused_insurance(effective, none), "起きなかった局面を unused と判定しない");
    require(!kadoka::insurance::is_unused_insurance(effective, AccidentType::MajorPieceLoss),
            "保険の事故が起きたのに unused と判定した");
    require(kadoka::insurance::is_unused_insurance(effective, AccidentType::KingAttack),
            "別の事故が起きた局面を unused と判定しない");
    require(!kadoka::insurance::is_unused_insurance(bare, none), "購入が無いのに unused と判定した");
    expect_invalid([&] { (void)kadoka::insurance::is_unused_insurance(effective, static_cast<AccidentType>(200)); },
                   "範囲外の事故の種類を拒否していない");

    // 6: CVaR 型の既定 alpha（#388 仮の値）
    require(near(kadoka::insurance::kDefaultCvarAlpha, 0.1), "CVaR の既定 alpha が 0.1 でない");
}

/* {
  "責務": "[test_names: 事故と復旧手段の識別子が範囲外で拒否されることを確かめる]",
  "処理": "[1: 範囲外の事故の種類を拒否する] [2: 範囲外の復旧手段を拒否する]"
} */
void test_names() {
    require(kadoka::insurance::accident_type_name(AccidentType::SearchUncertainty) == "SearchUncertainty",
            "事故の識別子が一致しない");
    require(kadoka::insurance::recovery_category_name(RecoveryCategory::KingShelter) == "KingShelter",
            "復旧手段の識別子が一致しない");
    expect_invalid([&] { (void)kadoka::insurance::accident_type_name(static_cast<AccidentType>(200)); },
                   "範囲外の事故の種類を拒否していない");
    expect_invalid([&] { (void)kadoka::insurance::recovery_category_name(static_cast<RecoveryCategory>(200)); },
                   "範囲外の復旧手段を拒否していない");
}

} // namespace

int main() {
    try {
        test_names();
        test_recovery_helpers();
        test_fixture_lost_escape();
        test_fixture_false_counterattack();
        test_fixture_multiple_accidents();
        test_premium_and_policy_validation();
        test_budget_bounds_candidates_and_accidents();
        test_selection_prefers_insured_aggression();
        test_judgements();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_insurance_policy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_insurance_policy_test passed\n";
    return 0;
}
