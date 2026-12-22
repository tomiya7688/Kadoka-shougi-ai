#include "kadoka/rosario/insurance.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::rosario::AccidentCoverage;
using kadoka::rosario::AccidentScenario;
using kadoka::rosario::AccidentType;
using kadoka::rosario::build_policy;
using kadoka::rosario::clip_accident_budget;
using kadoka::rosario::evaluate_accident;
using kadoka::rosario::insurance_coverage;
using kadoka::rosario::insurance_premium;
using kadoka::rosario::InsuranceConfig;
using kadoka::rosario::InsurancePolicy;
using kadoka::rosario::insured_score;
using kadoka::rosario::policy_to_json_line;
using kadoka::rosario::PremiumInput;
using kadoka::rosario::recovery_diversity;
using kadoka::rosario::recovery_probability;
using kadoka::rosario::RecoveryCategory;
using kadoka::rosario::RecoveryRoute;
using kadoka::rosario::route_success_probability;
using kadoka::rosario::select_insured_index;
using kadoka::rosario::uninsured_tail;

/* {
  "責務": "require: 失敗時に理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの浮動小数が許容差内で一致するかを判定する",
  "処理": ["1: 差の絶対値が 1e-9 以下か判定する"],
  "引数": {"a": "比較する値", "b": "比較する値"},
  "戻り値": "一致なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": "route: 復旧経路を1本作る（テスト用の簡易生成）",
  "処理": ["1: 引数の値を RecoveryRoute に詰める"],
  "引数": {"category": "復旧カテゴリ", "resource": "救済資源の識別子", "p": "見込み", "confidence": "確信度", "final_value": "復旧後の評価"},
  "戻り値": "作った復旧経路",
  "副作用": "なし",
  "エラー": "なし"
} */
RecoveryRoute route(RecoveryCategory category, const std::string& resource, double p, double confidence,
                    double final_value) {
    RecoveryRoute r;
    r.category = category;
    r.resource_id = resource;
    r.probability = p;
    r.confidence = confidence;
    r.final_value = final_value;
    return r;
}

/* {
  "責務": "scenario: 事故の場面を1つ作る（テスト用の簡易生成）",
  "処理": ["1: 引数の値を AccidentScenario に詰める"],
  "引数": {"type": "事故の種類", "weight": "事故の質量", "crash": "事故直後の評価", "floor": "生存の下限", "routes": "復旧経路の列"},
  "戻り値": "作った事故の場面",
  "副作用": "なし",
  "エラー": "なし"
} */
AccidentScenario scenario(AccidentType type, double weight, double crash, double floor,
                          std::vector<RecoveryRoute> routes) {
    AccidentScenario s;
    s.type = type;
    s.accident_weight = weight;
    s.crash_value = crash;
    s.survival_floor = floor;
    s.routes = std::move(routes);
    return s;
}

/* {
  "責務": "expect_throw: 関数が invalid_argument を送出することを確認する",
  "処理": ["1: 関数を実行し、invalid_argument が出なければ失敗とする"],
  "引数": {"fn": "実行する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "invalid_argument が出ない場合は std::runtime_error"
} */
template <typename Fn> void expect_throw(Fn fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "test_survival_floor_and_confidence: 確信度と生存の下限が見込みを割り引くことを検査する",
  "処理": [
    "1: 確信度 0.5 の経路は見込みを半分にする",
    "2: 生存の下限に届かない経路は 0 にする",
    "3: 偽の保険（見込みはあるが復旧できない）を検出する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_survival_floor_and_confidence() {
    require(near(route_success_probability(route(RecoveryCategory::KingEscape, "k", 0.9, 0.5, 300), 0.0), 0.45),
            "確信度で見込みを割り引くこと");
    require(near(route_success_probability(route(RecoveryCategory::KingEscape, "k", 0.9, 1.0, -50), 0.0), 0.0),
            "生存の下限に届かない復旧は成功しないこと");

    const AccidentScenario fake =
        scenario(AccidentType::KingAttack, 1.0, -800, 0.0, {route(RecoveryCategory::KingEscape, "k", 0.8, 1.0, -100)});
    const AccidentCoverage fake_eval = evaluate_accident(fake, InsuranceConfig{});
    require(near(fake_eval.recovery_probability, 0.0), "見かけの逃げ道は復旧確率 0 になること");
    require(fake_eval.false_insurance, "見かけの逃げ道は偽の保険として検出されること");

    const AccidentScenario real =
        scenario(AccidentType::KingAttack, 1.0, -800, 0.0, {route(RecoveryCategory::KingEscape, "k", 0.8, 1.0, 300)});
    require(!evaluate_accident(real, InsuranceConfig{}).false_insurance, "有効な復旧は偽の保険にならないこと");
}

/* {
  "責務": "test_resource_is_not_double_counted: 同じ救済資源の経路を二重に数えないことを検査する",
  "処理": [
    "1: 同じ資源の 0.5 と 0.4 は 0.5 になる",
    "2: 別の資源の 0.5 と 0.4 は 1 - 0.5×0.6 = 0.7 になる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_resource_is_not_double_counted() {
    const AccidentScenario same = scenario(AccidentType::MajorPieceLoss, 1.0, -500, 0.0,
                                           {route(RecoveryCategory::MaterialRecovery, "rook", 0.5, 1.0, 200),
                                            route(RecoveryCategory::PieceRetreat, "rook", 0.4, 1.0, 200)});
    require(near(recovery_probability(same), 0.5), "同じ救済資源は最大だけを残すこと");

    const AccidentScenario different = scenario(AccidentType::MajorPieceLoss, 1.0, -500, 0.0,
                                                {route(RecoveryCategory::MaterialRecovery, "rook", 0.5, 1.0, 200),
                                                 route(RecoveryCategory::PieceRetreat, "bishop", 0.4, 1.0, 200)});
    require(near(recovery_probability(different), 0.7), "独立な救済資源は 1 - Π(1 - p) で合わせること");
}

/* {
  "責務": "test_diversity_counts_categories: 多様性が異なる復旧カテゴリの数で決まることを検査する",
  "処理": [
    "1: 3 種類の有効なカテゴリで 1 になる",
    "2: 2 種類で 2/3 になる",
    "3: 同じカテゴリの複数経路は 1/3 のままになる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_diversity_counts_categories() {
    const InsuranceConfig config{};
    const AccidentScenario three = scenario(AccidentType::KingAttack, 1.0, -800, 0.0,
                                            {route(RecoveryCategory::KingEscape, "a", 0.5, 1.0, 200),
                                             route(RecoveryCategory::ForcingCounter, "b", 0.5, 1.0, 200),
                                             route(RecoveryCategory::Simplification, "c", 0.5, 1.0, 200)});
    require(near(recovery_diversity(three, config), 1.0), "3 種類のカテゴリで多様性 1 になること");

    const AccidentScenario two = scenario(AccidentType::KingAttack, 1.0, -800, 0.0,
                                          {route(RecoveryCategory::KingEscape, "a", 0.5, 1.0, 200),
                                           route(RecoveryCategory::ForcingCounter, "b", 0.5, 1.0, 200)});
    require(near(recovery_diversity(two, config), 2.0 / 3.0), "2 種類のカテゴリで 2/3 になること");

    const AccidentScenario same = scenario(AccidentType::KingAttack, 1.0, -800, 0.0,
                                           {route(RecoveryCategory::KingEscape, "a", 0.5, 1.0, 200),
                                            route(RecoveryCategory::KingEscape, "b", 0.5, 1.0, 200)});
    require(near(recovery_diversity(same, config), 1.0 / 3.0), "同じカテゴリの複数経路で多様性が増えないこと");
}

/* {
  "責務": "test_crash_value_does_not_raise_coverage: 事故直後の評価の大きさが補償を変えないことを検査する（報酬の抜け道の防止）",
  "処理": [
    "1: 事故直後の評価だけが違う2つの場面の補償が等しいことを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_crash_value_does_not_raise_coverage() {
    const std::vector<RecoveryRoute> routes{route(RecoveryCategory::KingEscape, "k", 0.8, 1.0, 600),
                                            route(RecoveryCategory::ForcingCounter, "c", 0.6, 1.0, 600)};
    const AccidentCoverage mild =
        evaluate_accident(scenario(AccidentType::MajorPieceLoss, 1.0, -100, 0.0, routes), InsuranceConfig{});
    const AccidentCoverage severe =
        evaluate_accident(scenario(AccidentType::MajorPieceLoss, 1.0, -4000, 0.0, routes), InsuranceConfig{});
    require(near(mild.coverage, severe.coverage), "事故直後の評価の大きさで補償が増えないこと");
}

/* {
  "責務": "test_uninsured_tail_is_uncovered_mass: 無保険の尾部が復旧できない事故の質量の割合になることを検査する",
  "処理": [
    "1: 質量 0.2 の無保険の事故と 0.8 の保険付きの事故で尾部は 0.2 になる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_uninsured_tail_is_uncovered_mass() {
    const InsuranceConfig config{};
    const std::vector<AccidentScenario> scenarios{
        scenario(AccidentType::TacticalRefutation, 0.2, -900, 0.0, {}),
        scenario(AccidentType::FailedAttack, 0.8, -200, 0.0, {route(RecoveryCategory::KingEscape, "k", 0.9, 1.0, 400)}),
    };
    std::vector<AccidentCoverage> evaluated;
    for (const AccidentScenario& s : scenarios)
        evaluated.push_back(evaluate_accident(s, config));
    require(near(uninsured_tail(evaluated), 0.2), "無保険の質量の割合が尾部になること");
}

/* {
  "責務": "test_cvar_takes_lower_tail: 補償の集計が平均ではなく下側尾部の平均になることを検査する",
  "処理": [
    "1: 補償 1（質量 0.8）と補償 0（質量 0.2）を alpha 0.2 で集計すると 0 になる（平均は 0.8）",
    "2: alpha 1 では平均 0.8 になる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_cvar_takes_lower_tail() {
    AccidentCoverage high{};
    high.accident_weight = 0.8;
    high.coverage = 1.0;
    AccidentCoverage low{};
    low.accident_weight = 0.2;
    low.coverage = 0.0;
    const std::vector<AccidentCoverage> accidents{high, low};
    require(near(insurance_coverage(accidents, 0.2), 0.0), "下側尾部の平均になること");
    require(near(insurance_coverage(accidents, 1.0), 0.8), "alpha 1 で質量の平均になること");
}

/* {
  "責務": "test_premium_and_score_formula: 保険料の和と InsuredScore の式を検査する",
  "処理": [
    "1: 保険料は内訳の和になる",
    "2: InsuredScore は primary + lambda×coverage - mu×premium - nu×tail になる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_premium_and_score_formula() {
    const PremiumInput premium{10.0, 2.0, 3.0, 5.0};
    require(near(insurance_premium(premium), 20.0), "保険料は内訳の和になること");

    InsuranceConfig config{};
    config.lambda = 2.0;
    config.mu = 0.5;
    config.nu = 4.0;
    // 620 + 2×0.5 - 0.5×20 - 4×0.25 = 620 + 1 - 10 - 1 = 610
    require(near(insured_score(620.0, 0.5, 20.0, 0.25, config), 610.0), "InsuredScore の式");
}

/* {
  "責務": "test_budget_keeps_top_weights: 事故数の予算が質量の大きい順の上位 K 件を残すことを検査する",
  "処理": [
    "1: 6件から上位 4 件を選ぶ",
    "2: 残った件は元の順序を保つ"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_budget_keeps_top_weights() {
    const std::vector<double> weights{0.05, 0.30, 0.10, 0.25, 0.02, 0.28};
    std::vector<AccidentScenario> scenarios;
    for (double w : weights)
        scenarios.push_back(scenario(AccidentType::StructureCollapse, w, 0.0, 0.0, {}));
    const auto clipped = clip_accident_budget(scenarios, 4);
    require(clipped.size() == 4, "上位 K 件に絞ること");
    // 上位は 0.30, 0.28, 0.25, 0.10 で、元の添字順（0.30, 0.10, 0.25, 0.28）に戻す
    require(near(clipped[0].accident_weight, 0.30) && near(clipped[1].accident_weight, 0.10) &&
                near(clipped[2].accident_weight, 0.25) && near(clipped[3].accident_weight, 0.28),
            "残した件が元の順序で並ぶこと");
}

/* {
  "責務": "test_no_evidence_adds_no_insurance: 根拠が無い時は保険を加点しないことを検査する",
  "処理": [
    "1: 事故が無ければ補償と尾部は 0、保険料だけを引く",
    "2: 質量 0 の事故だけでも根拠なしとする"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_no_evidence_adds_no_insurance() {
    InsuranceConfig config{};
    const PremiumInput premium{1.0, 0.0, 0.0, 0.0};
    const InsurancePolicy none = build_policy(0, 100.0, premium, {}, config);
    require(!none.has_accident_evidence, "事故が無ければ根拠なしとすること");
    require(near(none.coverage, 0.0) && near(none.uninsured_tail, 0.0), "根拠なしの補償と尾部は 0 とすること");
    require(near(none.insured_score, 100.0 - 1.0), "根拠なしは保険料だけを引くこと");

    const std::vector<AccidentScenario> zero{scenario(AccidentType::FailedAttack, 0.0, -500, 0.0,
                                                      {route(RecoveryCategory::KingEscape, "k", 0.9, 1.0, 300)})};
    require(!build_policy(1, 100.0, premium, zero, config).has_accident_evidence,
            "質量の合計が 0 なら根拠なしとすること");
}

/* {
  "責務": "test_insured_selection_prefers_covered_attack: 保険が効く攻めの手を、安全だが価値の低い手より選ぶことを検査する",
  "処理": [
    "1: 攻めの手（基準 8・補償が高い）は安全な手（基準 5・事故なし）より高い InsuredScore になる",
    "2: 同点は candidate_index の小さい方を選ぶ",
    "3: 空の列は nullopt を返す"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_insured_selection_prefers_covered_attack() {
    InsuranceConfig config{};
    config.lambda = 1.0;
    config.mu = 0.0;
    config.nu = 0.0;
    const std::vector<AccidentScenario> covered{
        scenario(AccidentType::TacticalRefutation, 1.0, -900, 0.0,
                 {route(RecoveryCategory::KingEscape, "k", 0.9, 1.0, 800),
                  route(RecoveryCategory::ForcingCounter, "c", 0.9, 1.0, 800),
                  route(RecoveryCategory::Simplification, "s", 0.9, 1.0, 800)}),
    };
    const InsurancePolicy attack = build_policy(1, 8.0, PremiumInput{}, covered, config);
    const InsurancePolicy safe = build_policy(2, 5.0, PremiumInput{}, {}, config);
    const std::vector<InsurancePolicy> policies{safe, attack};
    const auto chosen = select_insured_index(policies);
    require(chosen.has_value() && policies[*chosen].candidate_index == 1, "保険が効く攻めの手を選ぶこと");

    const InsurancePolicy tie_a = build_policy(7, 5.0, PremiumInput{}, {}, config);
    const InsurancePolicy tie_b = build_policy(3, 5.0, PremiumInput{}, {}, config);
    const std::vector<InsurancePolicy> ties{tie_a, tie_b};
    const auto tie_chosen = select_insured_index(ties);
    require(tie_chosen.has_value() && ties[*tie_chosen].candidate_index == 3,
            "同点は candidate_index の小さい方を選ぶこと");

    require(!select_insured_index(std::vector<InsurancePolicy>{}).has_value(), "空の列は nullopt を返すこと");
}

/* {
  "責務": "test_invalid_inputs_are_rejected: 不正な入力を拒否することを検査する",
  "処理": [
    "1: 負の質量を拒否する",
    "2: 範囲外の見込みを拒否する",
    "3: cvar_alpha 0 を拒否する",
    "4: 同じ経路の resource_id が空なら拒否する"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されない場合は std::runtime_error"
} */
void test_invalid_inputs_are_rejected() {
    const InsuranceConfig config{};
    expect_throw([&] { (void)evaluate_accident(scenario(AccidentType::KingAttack, -1.0, 0, 0, {}), config); },
                 "負の質量を拒否すること");
    expect_throw(
        [&] {
            (void)evaluate_accident(scenario(AccidentType::KingAttack, 1.0, 0, 0,
                                             {route(RecoveryCategory::KingEscape, "k", 1.5, 1.0, 100)}),
                                    config);
        },
        "見込み 1.5 を拒否すること");
    expect_throw([&] { (void)insurance_coverage(std::vector<AccidentCoverage>{}, 0.0); },
                 "cvar_alpha 0 を拒否すること");
    expect_throw(
        [&] {
            (void)evaluate_accident(
                scenario(AccidentType::KingAttack, 1.0, 0, 0, {route(RecoveryCategory::KingEscape, "", 0.5, 1.0, 100)}),
                config);
        },
        "空の resource_id を拒否すること");
}

/* {
  "責務": "test_policy_json_contains_schema_and_accidents: telemetry の1行 JSON が schema と事故の内訳を含むことを検査する",
  "処理": [
    "1: 1行であり schema と事故の種類名を含むことを確かめる"
  ],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_policy_json_contains_schema_and_accidents() {
    const InsuranceConfig config{};
    const std::vector<AccidentScenario> scenarios{
        scenario(AccidentType::MajorPieceLoss, 1.0, -500, 0.0,
                 {route(RecoveryCategory::MaterialRecovery, "rook", 0.5, 1.0, 200)})};
    const InsurancePolicy policy = build_policy(4, 300.0, PremiumInput{1.0, 0.0, 0.0, 0.0}, scenarios, config);
    const std::string line = policy_to_json_line(policy);
    require(line.find('\n') == std::string::npos, "telemetry は1行であること");
    require(line.find("\"schema\":\"rosario_policy_v0\"") != std::string::npos, "schema を含むこと");
    require(line.find("\"type\":\"MajorPieceLoss\"") != std::string::npos, "事故の種類名を含むこと");
    require(line.find("\"candidate_index\":4") != std::string::npos, "候補手の添字を含むこと");
}

} // namespace

int main() {
    try {
        test_survival_floor_and_confidence();
        test_resource_is_not_double_counted();
        test_diversity_counts_categories();
        test_crash_value_does_not_raise_coverage();
        test_uninsured_tail_is_uncovered_mass();
        test_cvar_takes_lower_tail();
        test_premium_and_score_formula();
        test_budget_keeps_top_weights();
        test_no_evidence_adds_no_insurance();
        test_insured_selection_prefers_covered_attack();
        test_invalid_inputs_are_rejected();
        test_policy_json_contains_schema_and_accidents();
    } catch (const std::exception& e) {
        std::cerr << "rosario_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "rosario_test passed\n";
    return 0;
}
