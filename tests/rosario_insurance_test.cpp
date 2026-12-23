#include "kadoka/rosario/insurance.hpp"

#include <cmath>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::rosario;

/*
{
  "責務": {"require": "条件が偽なら失敗理由を付けて例外を送出する（Release でも検査する）"},
  "処理": ["1: 条件が偽なら runtime_error を送出する"],
  "引数": {"condition": "期待する条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "条件が偽のとき"}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {"near": "2つの浮動小数が許容誤差内で等しいかを判定する"},
  "処理": ["1: 差の絶対値を許容誤差 1e-9 と比べる"],
  "引数": {"lhs": "比較する値", "rhs": "比較する値"},
  "戻り値": {"same": "許容誤差内なら true"},
  "副作用": [],
  "エラー": {}
}
*/
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/*
{
  "責務": {"make_route": "テスト用の復旧経路を作る"},
  "処理": ["1: 引数の値を経路の各フィールドに入れる"],
  "引数": {"kind": "復旧手段", "probability": "成功確率", "recovered": "復旧後の値", "confidence": "信頼度"},
  "戻り値": {"route": "復旧経路"},
  "副作用": [],
  "エラー": {}
}
*/
RecoveryRoute make_route(const RecoveryKind kind, const double probability, const double recovered,
                         const double confidence = 1.0) {
    RecoveryRoute route;
    route.kind = kind;
    route.probability = probability;
    route.recovered_value = recovered;
    route.confidence = confidence;
    return route;
}

/*
{
  "責務": {"test_recovery_gain": "復旧幅が復旧後の値から事故直後の値を引いた値になり、範囲外を拒否することを確かめる"},
  "処理": ["1: 復旧幅の値を確かめる", "2: 範囲外の値が例外になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_recovery_gain() {
    require(near(recovery_gain(-0.6, 0.2), 0.8), "gain must be recovered minus crash");
    bool rejected = false;
    try {
        (void)recovery_gain(1.5, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "out of range crash_value must be rejected");
}

/*
{
  "責務": {"test_diversity_and_probability": "1種類の経路は多様性 0、2種類は Gini-Simpson 指数と独立の和を取った確率になることを確かめる"},
  "処理": ["1: 1種類だけの多様性が 0 になるか確かめる", "2: 同じ確率の2種類の多様性が 0.5 になるか確かめる", "3: 2種類の成功確率が 1-(1-0.5)(1-0.5) になるか確かめる", "4: 空の入力が 0 になるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_diversity_and_probability() {
    const std::vector<double> single{0.8};
    const std::vector<double> pair{0.5, 0.5};
    require(near(recovery_diversity(single), 0.0), "single route must have zero diversity");
    require(near(recovery_diversity(pair), 0.5), "two equal routes must have diversity 0.5");
    require(near(recovery_probability(pair), 0.75), "independent routes must combine to 0.75");
    require(near(recovery_diversity(std::span<const double>{}), 0.0), "empty routes must have zero diversity");
    require(near(recovery_probability(std::span<const double>{}), 0.0), "empty routes must have zero probability");
}

/*
{
  "責務": {"test_tail_weighted_mean": "悪い側の質量の平均になり、alpha=1 で重み付き平均になることを確かめる"},
  "処理": ["1: 悪い側10%の平均が最小の値になるか確かめる", "2: alpha=1 が重み付き平均になるか確かめる", "3: 重みの合計が 0 なら 0 になるか確かめる", "4: 件数の不一致を拒否するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_tail_weighted_mean() {
    const std::vector<double> values{0.9, 0.2};
    const std::vector<double> weights{0.9, 0.1};
    require(near(tail_weighted_mean(values, weights, 0.1), 0.2), "worst 10% mass must be the low value");
    require(near(tail_weighted_mean(values, weights, 1.0), 0.9 * 0.9 + 0.2 * 0.1), "alpha 1 must be weighted mean");
    const std::vector<double> zero{0.0, 0.0};
    require(near(tail_weighted_mean(values, zero, 0.5), 0.0), "zero total weight must give 0");
    bool rejected = false;
    try {
        (void)tail_weighted_mean(std::span<const double>(values).first(1), weights, 0.5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "size mismatch must be rejected");
}

/*
{
  "責務": {"test_premium": "保険料が4項目の和になり、負の項目を拒否することを確かめる"},
  "処理": ["1: 4項目の和を確かめる", "2: 負の項目が例外になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_premium() {
    Premium premium;
    premium.immediate_sacrifice = 0.1;
    premium.tempo_cost = 0.02;
    premium.passive_piece_cost = 0.03;
    premium.opportunity_cost = 0.05;
    require(near(insurance_premium(premium), 0.2), "premium must be the sum of four items");
    premium.tempo_cost = -0.1;
    bool rejected = false;
    try {
        (void)insurance_premium(premium);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative premium item must be rejected");
}

/*
{
  "責務": {"test_false_insurance": "低い信頼度の経路は補償を割り引き、生存の下限を下回る逃げ道は補償にも復旧にも数えないことを確かめる"},
  "処理": ["1: 同じ経路で信頼度が低いほど補償が小さくなるか確かめる", "2: 復旧後に詰む逃げ道が除かれ、補償外になるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_false_insurance() {
    const InsuranceConfig config;
    AccidentCase trusted;
    trusted.type = AccidentType::MajorPieceLoss;
    trusted.weight = 0.2;
    trusted.crash_value = -0.4;
    trusted.routes = {make_route(RecoveryKind::Counterplay, 0.9, 0.2, 0.9),
                      make_route(RecoveryKind::KingEscape, 0.8, 0.2, 0.9)};
    AccidentCase doubtful = trusted;
    doubtful.routes = {make_route(RecoveryKind::Counterplay, 0.9, 0.2, 0.1),
                       make_route(RecoveryKind::KingEscape, 0.8, 0.2, 0.1)};
    const auto high = evaluate_accident(trusted, config);
    const auto low = evaluate_accident(doubtful, config);
    require(high.coverage > 0.0, "trusted routes must give coverage");
    require(low.coverage < high.coverage, "low confidence must discount coverage");

    // 逃げ道に見えるが復旧後に詰む経路は除かれ、補償外になる
    AccidentCase ruin;
    ruin.type = AccidentType::KingAttack;
    ruin.weight = 0.3;
    ruin.crash_value = -0.9;
    ruin.routes = {make_route(RecoveryKind::KingEscape, 0.95, -0.9)};
    const auto trap = evaluate_accident(ruin, config);
    require(trap.dropped_routes == 1, "route below survival floor must be dropped");
    require(near(trap.coverage, 0.0), "dropped route must give no coverage");
    require(trap.uninsured, "accident without a surviving route must be uninsured");
}

/*
{
  "責務": {"test_reward_hack_guard": "補償が事故直後の値や復旧幅に依存せず、復旧後の値だけで決まることを確かめる"},
  "処理": ["1: 事故直後の値だけが違う2つの事故の補償が同じになるか確かめる", "2: 復旧幅は違うことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_reward_hack_guard() {
    const InsuranceConfig config;
    AccidentCase deep;
    deep.weight = 0.2;
    deep.crash_value = -0.9;
    deep.routes = {make_route(RecoveryKind::Counterplay, 0.9, 0.2), make_route(RecoveryKind::KingEscape, 0.8, 0.2)};
    AccidentCase shallow = deep;
    shallow.crash_value = 0.1;
    const auto a = evaluate_accident(deep, config);
    const auto b = evaluate_accident(shallow, config);
    require(near(a.coverage, b.coverage), "coverage must not depend on crash value");
    require(recovery_gain(deep.crash_value, a.recovered_value) > recovery_gain(shallow.crash_value, b.recovered_value),
            "recovery gain itself does reward the deeper crash");
}

/*
{
  "責務": {"test_diversity_raises_coverage": "同じ最大確率でも種類が分かれた経路の方が補償が大きく、1本だけの経路は補償が 0 になることを確かめる"},
  "処理": ["1: 1種類だけの補償が 0 になるか確かめる", "2: 2種類の補償が正になるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_diversity_raises_coverage() {
    const InsuranceConfig config;
    AccidentCase one;
    one.weight = 0.1;
    one.crash_value = -0.5;
    one.routes = {make_route(RecoveryKind::Counterplay, 0.8, 0.3)};
    const auto single = evaluate_accident(one, config);
    require(near(single.coverage, 0.0), "single route must give zero coverage");
    require(!single.uninsured, "single viable route must not be uninsured");

    AccidentCase two = one;
    two.routes.push_back(make_route(RecoveryKind::KingEscape, 0.8, 0.3));
    const auto pair = evaluate_accident(two, config);
    require(pair.coverage > 0.0, "two kinds of routes must give coverage");
}

/*
{
  "責務": {"test_policy_telemetry": "候補手の保険契約が補償・保険料・補償外の尾部を正しく集計し、InsuredScore を式どおりに求めることを確かめる"},
  "処理": ["1: 補償外の事故の重みが補償外の尾部になるか確かめる", "2: 保険料の合計を確かめる", "3: InsuredScore が式どおりになるか確かめる", "4: 同じ入力で同じ結果になるか確かめる", "5: 事故の重みの合計が 1 を超えると拒否するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_policy_telemetry() {
    const InsuranceConfig config;
    AccidentCase covered;
    covered.type = AccidentType::FailedAttack;
    covered.weight = 0.2;
    covered.crash_value = -0.3;
    covered.routes = {make_route(RecoveryKind::Counterplay, 0.9, 0.2), make_route(RecoveryKind::KingEscape, 0.8, 0.2)};
    AccidentCase open;
    open.type = AccidentType::KingAttack;
    open.weight = 0.1;
    open.crash_value = -0.8;
    const std::vector<AccidentCase> accidents{covered, open};

    Premium premium;
    premium.tempo_cost = 0.05;
    const auto policy = build_insurance_policy(0.3, premium, accidents, config);
    require(near(policy.uninsured_tail, 0.1), "accident without route must be the uninsured tail");
    require(near(policy.premium, 0.05), "premium must be the sum of items");
    require(policy.accidents.size() == 2, "telemetry must keep every accident");
    const double expected = 0.3 + config.lambda * policy.coverage - config.premium_weight * policy.premium -
                            config.uninsured_weight * policy.uninsured_tail;
    require(near(policy.insured_score, expected), "insured score must follow the formula");
    require(near(insured_score(0.3, policy.coverage, policy.premium, policy.uninsured_tail, config), expected),
            "insured_score must agree with build_insurance_policy");

    const auto again = build_insurance_policy(0.3, premium, accidents, config);
    require(near(again.insured_score, policy.insured_score), "same input must give the same score");

    AccidentCase heavy = covered;
    heavy.weight = 0.95;
    bool rejected = false;
    try {
        (void)build_insurance_policy(0.0, premium, std::vector<AccidentCase>{covered, heavy}, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "accident weights above 1 in total must be rejected");
}

/*
{
  "責務": {"test_config_validation": "設定の範囲外（alpha=0、viable_probability=0、負の重み）を拒否することを確かめる"},
  "処理": ["1: alpha が 0 の時に拒否されるか確かめる", "2: viable_probability が 0 の時に拒否されるか確かめる", "3: 負の重みが拒否されるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {"runtime_error": "期待と異なるとき"}
}
*/
void test_config_validation() {
    AccidentCase accident;
    accident.weight = 0.1;
    accident.crash_value = 0.0;

    InsuranceConfig bad_alpha;
    bad_alpha.cvar_alpha = 0.0;
    InsuranceConfig bad_viable;
    bad_viable.viable_probability = 0.0;
    InsuranceConfig bad_weight;
    bad_weight.lambda = -1.0;
    for (const InsuranceConfig* config : {&bad_alpha, &bad_viable, &bad_weight}) {
        bool rejected = false;
        try {
            (void)evaluate_accident(accident, *config);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid config must be rejected");
    }
}

} // namespace

/*
{
  "責務": {"main": "十字架のロザリオの保険評価の純関数と値の集計を固定入力で検査する"},
  "処理": ["1: 各検査を順に実行する", "2: 失敗があれば理由を表示して 1 を返す"],
  "引数": {},
  "戻り値": {"exit_code": "全て成功なら 0"},
  "副作用": ["標準エラーへ失敗理由を出す"],
  "エラー": {"runtime_error": "検査の失敗（main で捕捉する）"}
}
*/
int main() {
    try {
        test_recovery_gain();
        test_diversity_and_probability();
        test_tail_weighted_mean();
        test_premium();
        test_false_insurance();
        test_reward_hack_guard();
        test_diversity_raises_coverage();
        test_policy_telemetry();
        test_config_validation();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_rosario_insurance_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_rosario_insurance_test passed\n";
    return 0;
}
