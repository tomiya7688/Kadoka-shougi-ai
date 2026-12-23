#include "kadoka/insurance/rosary_insurance.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::insurance;

/*
{
  "責務": { "expect": "失敗した契約検証を、メッセージ付きの例外としてテスト失敗へ変換する" },
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["1: 条件が偽なら例外を送出する"],
  "戻り値": "なし"
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "near": "2つの浮動小数点数が許容誤差内で一致するかを調べる" },
  "引数": { "lhs": "一方の値", "rhs": "もう一方の値" },
  "戻り値": { "ok": "差が 1e-9 以下なら true" }
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

/*
{
  "責務": { "route": "復旧経路を1つ作る補助" },
  "引数": { "kind": "復旧手段", "status": "検証状態", "value": "復旧後の評価値" },
  "戻り値": { "route": "作った復旧経路" }
}
*/
RecoveryRoute route(RecoveryRouteKind kind, RouteStatus status, double value) {
    RecoveryRoute result;
    result.kind = kind;
    result.status = status;
    result.recovered_value = value;
    return result;
}

/*
{
  "責務": { "accident": "事故を1つ作る補助" },
  "引数": { "type": "事故の種類", "weight": "重み", "crash": "事故直後の評価値", "probability": "復旧確率", "confidence": "信頼度", "routes": "復旧経路" },
  "戻り値": { "accident": "作った事故" }
}
*/
AccidentCoverage accident(AccidentType type, double weight, double crash, double probability, double confidence,
                          std::vector<RecoveryRoute> routes) {
    AccidentCoverage result;
    result.type = type;
    result.accident_weight = weight;
    result.crash_value = crash;
    result.recovery_probability = probability;
    result.confidence = confidence;
    result.routes = std::move(routes);
    return result;
}

/*
{
  "責務": { "test_recovery_value": "復旧後の評価値と復旧幅が、検証済みの経路だけから決まることを検証する" },
  "処理": ["1: 検証済みの最大値を使う", "2: 偽の保険の値は使わない", "3: 検証済みが無ければ復旧幅は0になる"]
}
*/
void test_recovery_value() {
    const AccidentCoverage a = accident(AccidentType::MajorPieceLoss, 1.0, -400.0, 0.5, 1.0,
                                        {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 100.0),
                                         route(RecoveryRouteKind::Compensation, RouteStatus::Verified, 250.0),
                                         route(RecoveryRouteKind::Counterplay, RouteStatus::Refuted, 900.0)});
    expect(near(recovered_value(a), 250.0), "検証済みの最大の復旧後評価値を使うこと");
    expect(near(recovery_gain(a), 650.0), "復旧幅は復旧後評価値から事故直後評価値を引いた値であること");

    const AccidentCoverage none = accident(AccidentType::KingAttack, 1.0, -300.0, 0.9, 1.0,
                                           {route(RecoveryRouteKind::KingEscape, RouteStatus::Unknown, 500.0)});
    expect(near(recovered_value(none), -300.0), "検証済みが無ければ事故直後の評価値を使うこと");
    expect(near(recovery_gain(none), 0.0), "検証済みが無ければ復旧幅は0であること");
}

/*
{
  "責務": { "test_diversity_and_budget_cap": "同じ種類の経路を二重計上せず、多様性が上限で頭打ちになることを検証する" },
  "処理": ["1: 同じ種類の検証済み経路は1つと数える", "2: 種類数が上限を超えたら1で頭打ちにする", "3: 上限0は例外にする"]
}
*/
void test_diversity_and_budget_cap() {
    InsuranceConfig config;
    config.max_recovery_routes = 4;
    const AccidentCoverage dup = accident(AccidentType::TacticalRefutation, 1.0, -100.0, 1.0, 1.0,
                                          {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 10.0),
                                           route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 20.0)});
    expect(effective_route_kinds(dup) == 1, "同じ種類の経路は1つと数えること");
    expect(near(recovery_diversity(dup, config), 0.25), "多様性は種類数を上限で割った値であること");

    std::vector<RecoveryRoute> many;
    for (RecoveryRouteKind kind :
         {RecoveryRouteKind::KingEscape, RecoveryRouteKind::Counterplay, RecoveryRouteKind::Compensation,
          RecoveryRouteKind::Simplification, RecoveryRouteKind::MaterialRecovery}) {
        many.push_back(route(kind, RouteStatus::Verified, 1.0));
    }
    const AccidentCoverage wide = accident(AccidentType::FailedAttack, 1.0, 0.0, 1.0, 1.0, many);
    expect(near(recovery_diversity(wide, config), 1.0), "多様性は1で頭打ちになること");

    InsuranceConfig zero = config;
    zero.max_recovery_routes = 0;
    bool thrown = false;
    try {
        (void)recovery_diversity(wide, zero);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "max_recovery_routes が 0 なら例外にすること");
}

/*
{
  "責務": { "test_coverage_formula": "Coverage が 復旧確率 * 正規化した復旧後評価値 * 多様性 * 信頼度 で求まることを検証する" },
  "処理": ["1: 手で計算した値と一致するか調べる", "2: 復旧後評価値が負なら補償は0になることを調べる"]
}
*/
void test_coverage_formula() {
    InsuranceConfig config;
    config.value_scale = 1000.0;
    config.max_recovery_routes = 4;
    // 復旧確率 0.5 * 500/1000 * 2種類/4 * 信頼度 0.8 = 0.1
    const AccidentCoverage a = accident(AccidentType::MajorPieceLoss, 1.0, -200.0, 0.5, 0.8,
                                        {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 500.0),
                                         route(RecoveryRouteKind::Compensation, RouteStatus::Verified, 300.0)});
    expect(near(accident_coverage(a, config), 0.1), "Coverage の式が手計算と一致すること");

    // 大事故ほど復旧幅が大きくても、復旧後の絶対値が負なら補償は0であること（reward hacking の防止）
    const AccidentCoverage deep = accident(AccidentType::StructureCollapse, 1.0, -4000.0, 1.0, 1.0,
                                           {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, -10.0),
                                            route(RecoveryRouteKind::Counterplay, RouteStatus::Verified, -20.0)});
    expect(near(recovery_gain(deep), 3990.0), "復旧幅は大きくても、補償は別に評価すること");
    expect(near(accident_coverage(deep, config), 0.0), "復旧後の絶対値が負なら補償は0であること");
}

/*
{
  "責務": { "test_false_insurance": "偽の保険（Refuted）が補償に数えられず、件数として記録され、未検証（Unknown）は補償に数えられないことを検証する" },
  "処理": ["1: Refuted を含めても補償が変わらないことを調べる", "2: Refuted の件数を数える", "3: Unknown は偽の保険として数えないことを調べる"]
}
*/
void test_false_insurance() {
    InsuranceConfig config;
    const AccidentCoverage clean = accident(AccidentType::MajorPieceLoss, 1.0, -100.0, 1.0, 1.0,
                                            {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 600.0)});
    const AccidentCoverage with_false = accident(AccidentType::MajorPieceLoss, 1.0, -100.0, 1.0, 1.0,
                                                 {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 600.0),
                                                  route(RecoveryRouteKind::Compensation, RouteStatus::Refuted, 900.0)});
    expect(near(accident_coverage(clean, config), accident_coverage(with_false, config)),
           "偽の保険は補償を増やさないこと");
    expect(count_refuted_routes(with_false) == 1, "偽の保険の件数を記録すること");

    const AccidentCoverage unknown = accident(AccidentType::KingAttack, 1.0, -100.0, 1.0, 1.0,
                                              {route(RecoveryRouteKind::KingEscape, RouteStatus::Unknown, 600.0)});
    expect(near(accident_coverage(unknown, config), 0.0), "未検証の経路は補償に数えないこと");
    expect(count_refuted_routes(unknown) == 0, "未検証の経路は偽の保険として数えないこと");

    const std::vector<AccidentCoverage> set{with_false};
    const InsurancePolicy policy = evaluate_policy(0, 0.0, PremiumCost{}, set, config);
    expect(policy.false_insurance_count == 1, "契約の telemetry に偽の保険の件数を記録すること");
}

/*
{
  "責務": { "test_cvar_and_tail": "補償の CVaR と補償外の尾部が、手計算と一致することを検証する" },
  "処理": ["1: 等重みの CVaR(0.5) が下位半分の平均になることを調べる", "2: alpha=1 なら平均になることを調べる", "3: 補償外の尾部が重みの割合になることを調べる", "4: 重みの合計が0なら尾部は0になることを調べる"]
}
*/
void test_cvar_and_tail() {
    expect(near(weighted_cvar({0.0, 10.0}, {1.0, 1.0}, 0.5), 0.0), "CVaR(0.5) は下位半分の平均であること");
    expect(near(weighted_cvar({0.0, 10.0}, {1.0, 3.0}, 0.5), 5.0), "重みが偏っても下位の質量で平均すること");
    expect(near(weighted_cvar({0.0, 10.0}, {1.0, 1.0}, 1.0), 5.0), "alpha=1 なら平均になること");

    const std::vector<AccidentCoverage> accidents{
        accident(AccidentType::MajorPieceLoss, 1.0, -100.0, 1.0, 1.0, {}),
        accident(AccidentType::KingAttack, 3.0, -100.0, 1.0, 1.0,
                 {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 500.0)}),
    };
    expect(near(uninsured_tail(accidents), 0.25), "補償外の尾部は補償の無い事故の重みの割合であること");

    const std::vector<AccidentCoverage> zero{accident(AccidentType::KingAttack, 0.0, 0.0, 1.0, 1.0, {})};
    expect(near(uninsured_tail(zero), 0.0), "重みの合計が0なら尾部は0であること");
    expect(near(insurance_coverage({}, InsuranceConfig{}), 0.0), "事故が無ければ補償は0であること");
}

/*
{
  "責務": { "test_premium_and_policy": "保険料の合計と InsuredScore の式が手計算と一致することを検証する" },
  "処理": ["1: 保険料は4費用の和であること", "2: InsuredScore = primary + lambda*coverage - mu*premium - nu*tail を調べる", "3: 事故が無い場合は primary - premium になることを調べる"]
}
*/
void test_premium_and_policy() {
    PremiumCost cost;
    cost.immediate_value_sacrifice = 1.0;
    cost.tempo_cost = 2.0;
    cost.passive_piece_cost = 3.0;
    cost.opportunity_cost = 4.0;
    expect(near(insurance_premium(cost), 10.0), "保険料は4費用の合計であること");

    InsuranceConfig config;
    config.value_scale = 1000.0;
    config.max_recovery_routes = 4;
    config.lambda = 300.0;
    config.mu = 1.0;
    config.nu = 500.0;
    // 補償: 確率1 * 800/1000 * 2種類/4 * 信頼度1 = 0.4 ; 補償外の尾部: 0 ; 保険料: 10
    // InsuredScore = 620 + 300*0.4 - 1*10 - 500*0 = 730
    const std::vector<AccidentCoverage> accidents{
        accident(AccidentType::TacticalRefutation, 1.0, -200.0, 1.0, 1.0,
                 {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 800.0),
                  route(RecoveryRouteKind::Counterplay, RouteStatus::Verified, 500.0)})};
    PremiumCost premium;
    premium.tempo_cost = 10.0;
    const InsurancePolicy policy = evaluate_policy(7, 620.0, premium, accidents, config);
    expect(policy.candidate_index == 7, "候補番号を保存すること");
    expect(near(policy.coverage, 0.4), "補償の値が手計算と一致すること");
    expect(near(policy.uninsured_tail, 0.0), "補償外の尾部が手計算と一致すること");
    expect(near(policy.insured_score, 730.0), "InsuredScore が手計算と一致すること");

    const InsurancePolicy bare = evaluate_policy(1, 100.0, PremiumCost{}, {}, config);
    expect(near(bare.insured_score, 100.0), "事故が無ければ InsuredScore は primary と一致すること");
    expect(near(bare.uninsured_tail, 0.0), "事故が無ければ補償外の尾部は0であること");
}

/*
{
  "責務": { "test_budget": "事故は重み降順・同点は種類の順で上位K件に絞られ、根手は上位N件に絞られることを検証する" },
  "処理": ["1: 重みの大きい事故だけが残ること", "2: 同点は種類の小さい順になること", "3: 根手は評価値の降順、同点は番号の小さい順で上位N件になること", "4: 上限0は例外にすること"]
}
*/
void test_budget() {
    InsuranceBudget budget;
    budget.accident_top_k = 2;
    const std::vector<AccidentCoverage> accidents{
        accident(AccidentType::KingAttack, 0.2, 0.0, 0.0, 1.0, {}),
        accident(AccidentType::FailedAttack, 0.5, 0.0, 0.0, 1.0, {}),
        accident(AccidentType::MajorPieceLoss, 0.5, 0.0, 0.0, 1.0, {}),
    };
    const std::vector<AccidentCoverage> kept = apply_accident_budget(accidents, budget);
    expect(kept.size() == 2, "事故は上位K件に絞ること");
    expect(kept[0].type == AccidentType::MajorPieceLoss, "同点の事故は種類の小さい順になること");
    expect(kept[1].type == AccidentType::FailedAttack, "重みの大きい順に並ぶこと");

    InsuranceBudget roots;
    roots.root_top_n = 3;
    const std::vector<std::size_t> picked = select_root_candidates({5.0, 9.0, 9.0, 1.0, 7.0}, roots);
    expect(picked.size() == 3, "根手は上位N件に絞ること");
    expect(picked[0] == 1 && picked[1] == 2 && picked[2] == 4, "根手は評価値の降順、同点は番号の小さい順であること");

    InsuranceBudget invalid;
    invalid.root_top_n = 0;
    bool thrown = false;
    try {
        (void)select_root_candidates({1.0}, invalid);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "root_top_n が 0 なら例外にすること");
}

/*
{
  "責務": { "test_root_pipeline": "上位N件の根手だけが事故集合の取得対象になり、結果が候補番号順で返ることを検証する" },
  "処理": ["1: 取得の呼び出しが上位N件だけに行われることを調べる", "2: 返る契約が候補番号順であることを調べる", "3: 同じ入力なら同じ結果になることを調べる"]
}
*/
void test_root_pipeline() {
    InsuranceBudget budget;
    budget.root_top_n = 2;
    budget.accident_top_k = 4;
    std::vector<std::size_t> asked;
    const AccidentSource source = [&asked](std::size_t index) {
        asked.push_back(index);
        return std::vector<AccidentCoverage>{
            accident(AccidentType::KingAttack, 1.0, -50.0, 0.5, 1.0,
                     {route(RecoveryRouteKind::KingEscape, RouteStatus::Verified, 300.0)})};
    };
    const std::vector<double> primary{10.0, 40.0, 30.0, 20.0};
    const std::vector<PremiumCost> premiums(4);
    const std::vector<InsurancePolicy> first =
        evaluate_root_candidates(primary, premiums, source, InsuranceConfig{}, budget);
    expect(asked.size() == 2, "事故集合の取得は上位N件だけに行うこと");
    expect(first.size() == 2 && first[0].candidate_index == 1 && first[1].candidate_index == 2,
           "契約は候補番号の順で返ること");

    const std::vector<InsurancePolicy> second =
        evaluate_root_candidates(primary, premiums, source, InsuranceConfig{}, budget);
    expect(near(first[0].insured_score, second[0].insured_score) &&
               near(first[1].insured_score, second[1].insured_score),
           "同じ入力なら同じ結果になること");

    bool thrown = false;
    try {
        (void)evaluate_root_candidates(primary, std::vector<PremiumCost>(3), source, InsuranceConfig{}, budget);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "primary_values と premiums の長さが違えば例外にすること");
}

/*
{
  "責務": { "test_select_insured": "InsuredScore が最大の契約を選び、同点は番号の小さい方、空なら何も選ばないことを検証する" },
  "処理": ["1: 最大のスコアを選ぶ", "2: 同点は番号の小さい方を選ぶ", "3: 空なら空を返す"]
}
*/
void test_select_insured() {
    expect(!select_insured({}).has_value(), "契約が無ければ何も選ばないこと");
    InsurancePolicy low;
    low.candidate_index = 0;
    low.insured_score = 10.0;
    InsurancePolicy high;
    high.candidate_index = 3;
    high.insured_score = 50.0;
    InsurancePolicy tie;
    tie.candidate_index = 1;
    tie.insured_score = 50.0;
    expect(select_insured({low, high}) == std::optional<std::size_t>{3}, "最大の InsuredScore を選ぶこと");
    expect(select_insured({high, tie}) == std::optional<std::size_t>{1}, "同点は候補番号の小さい方を選ぶこと");
}

/*
{
  "責務": { "test_invalid_inputs": "範囲外の入力が例外として拒否されることを検証する" },
  "処理": ["1: 確率が1を超える事故を拒否する", "2: 負の重みを拒否する", "3: alpha が範囲外なら拒否する", "4: 負の保険料を拒否する", "5: 空の事故集合は拒否しない"]
}
*/
void test_invalid_inputs() {
    auto rejects = [](auto&& fn) {
        try {
            fn();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const InsuranceConfig config;
    expect(
        rejects([&] { (void)accident_coverage(accident(AccidentType::KingAttack, 1.0, 0.0, 1.5, 1.0, {}), config); }),
        "復旧確率が1を超えたら拒否すること");
    expect(rejects([&] { (void)uninsured_tail({accident(AccidentType::KingAttack, -1.0, 0.0, 0.0, 1.0, {})}); }),
           "負の重みは拒否すること");
    expect(rejects([&] { (void)weighted_cvar({1.0}, {1.0}, 0.0); }), "alpha が0なら拒否すること");
    expect(rejects([&] { (void)weighted_cvar({1.0, 2.0}, {1.0}, 0.5); }), "長さが違えば拒否すること");
    PremiumCost negative;
    negative.tempo_cost = -1.0;
    expect(rejects([&] { (void)insurance_premium(negative); }), "負の保険料は拒否すること");
    expect(!rejects([&] { (void)evaluate_policy(0, 0.0, PremiumCost{}, {}, config); }), "空の事故集合は拒否しないこと");
}

} // namespace

int main() {
    try {
        test_recovery_value();
        test_diversity_and_budget_cap();
        test_coverage_formula();
        test_false_insurance();
        test_cvar_and_tail();
        test_premium_and_policy();
        test_budget();
        test_root_pipeline();
        test_select_insured();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
