#include "kadoka/insurance/insurance.hpp"

#include <cmath>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::insurance::AccidentCoverage;
using kadoka::insurance::AccidentType;
using kadoka::insurance::InsuranceEvaluation;
using kadoka::insurance::InsuranceParams;
using kadoka::insurance::PremiumInputs;
using kadoka::insurance::RecoveryCategory;
using kadoka::insurance::RecoveryRoute;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [near: 2つの実数が許容誤差内で一致するかを返す],
//   処理: [1: 差の絶対値を1e-9と比べる],
//   引数: [lhs: 比較する値] [rhs: 比較する値],
//   戻り値: [一致すれば true],
//   エラー: [なし]
// }
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

// {
//   責務: [expect_invalid: 関数が invalid_argument を送出することを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument なら成功とする],
//   引数: [label: 失敗時の表示名] [action: 実行する処理],
//   戻り値: [],
//   エラー: [送出されなければ runtime_error]
// }
template <typename Action> void expect_invalid(const std::string& label, Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected invalid_argument: " + label);
}

// {
//   責務: [viable_accident: 復旧経路が2本（分類が2種）ある標準の事故シナリオを作る（検証用の固定値）],
//   処理: [1: 危険な重みと経路を固定値で詰める],
//   引数: [weight: 事故の発生重み],
//   戻り値: [作った事故シナリオ],
//   エラー: [なし]
// }
AccidentCoverage viable_accident(double weight) {
    AccidentCoverage accident;
    accident.type = AccidentType::MajorPieceLoss;
    accident.accident_weight = weight;
    accident.crash_value = 0.2;
    accident.recovered_value = 0.8;
    accident.policy_confidence = 1.0;
    accident.routes = {RecoveryRoute{RecoveryCategory::EscapeRoute, 0.6},
                       RecoveryRoute{RecoveryCategory::Counterplay, 0.4}};
    return accident;
}

// {
//   責務: [hopeless_accident: 有効な復旧経路が無い事故シナリオを作る（無保険の検証用）],
//   処理: [1: 経路を空にした事故を作る],
//   引数: [weight: 事故の発生重み],
//   戻り値: [作った事故シナリオ],
//   エラー: [なし]
// }
AccidentCoverage hopeless_accident(double weight) {
    AccidentCoverage accident = viable_accident(weight);
    accident.routes.clear();
    return accident;
}

// {
//   責務: [test_recovery_gain_and_diversity: 回復幅と経路の多様性（同分類は1つ・非有効は数えない）を検証する],
//   処理: [1: 回復幅を確かめる] [2: 重複と非有効経路を含む多様性を確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [失敗時 runtime_error]
// }
void test_recovery_gain_and_diversity() {
    const InsuranceParams params;
    const AccidentCoverage accident = viable_accident(0.5);
    require(near(kadoka::insurance::recovery_gain(accident), 0.6), "回復幅は復旧後−事故直後");
    // 2本の異なる分類が有効 → 2/4
    require(near(kadoka::insurance::recovery_diversity(accident, params), 0.5), "異なる分類2種は 2/4");

    AccidentCoverage dup = viable_accident(0.5);
    dup.routes = {RecoveryRoute{RecoveryCategory::EscapeRoute, 0.6}, RecoveryRoute{RecoveryCategory::EscapeRoute, 0.3},
                  RecoveryRoute{RecoveryCategory::MaterialRecovery, 0.01}};
    // 同じ分類は1つ、0.01 は下限 0.05 未満なので数えない → 1/4
    require(near(kadoka::insurance::recovery_diversity(dup, params), 0.25), "同分類は1つ、非有効は数えない");
    require(near(kadoka::insurance::recovery_probability(dup, params), 0.6), "復旧確率は有効経路の最大値");
}

// {
//   責務: [test_coverage_and_false_insurance: 被覆の式と、見立てが不確かな時の割引（false insurance）を検証する],
//   処理: [1: 標準の被覆 0.6×0.8×0.5 を確かめる] [2: 確からしさ0.1で割り引かれることを確かめる] [3: 生存の下限未満で0になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [失敗時 runtime_error]
// }
void test_coverage_and_false_insurance() {
    const InsuranceParams params;
    require(near(kadoka::insurance::accident_coverage(viable_accident(0.5), params), 0.24),
            "被覆は 0.6×0.8×0.5×1.0 = 0.24");

    // 復旧は見かけ上強いが見立てが0.1: 0.9×1×1×0.1 = 0.09（割引されて 0.9 のままにならない）
    AccidentCoverage fake = viable_accident(0.5);
    fake.routes = {RecoveryRoute{RecoveryCategory::EscapeRoute, 0.9}, RecoveryRoute{RecoveryCategory::Counterplay, 0.5},
                   RecoveryRoute{RecoveryCategory::Compensation, 0.5},
                   RecoveryRoute{RecoveryCategory::KingShelter, 0.5}};
    fake.recovered_value = 1.0;
    fake.policy_confidence = 0.1;
    require(near(kadoka::insurance::accident_coverage(fake, params), 0.09), "false insurance は確からしさで割り引く");

    AccidentCoverage lost = viable_accident(0.5);
    lost.recovered_value = -0.5;
    require(near(kadoka::insurance::accident_coverage(lost, params), 0.0), "生存の下限未満は被覆0");
}

// {
//   責務: [test_aggregation_and_tail: CVaR 型の集約・無保険の尾部・保険料を検証する],
//   処理: [1: alpha=0.5 で悪い側の被覆を採ることを確かめる] [2: alpha=1 で平均になることを確かめる] [3: 無保険の質量と保険料の合計を確かめる] [4: 事故なしは被覆0],
//   引数: [なし],
//   戻り値: [],
//   エラー: [失敗時 runtime_error]
// }
void test_aggregation_and_tail() {
    InsuranceParams params;
    const std::vector<AccidentCoverage> pair = {hopeless_accident(0.5), viable_accident(0.5)};
    // 被覆は 0 と 0.24。alpha=0.5 は悪い側 0.5 だけ → 0
    require(near(kadoka::insurance::insurance_coverage(pair, params), 0.0), "CVaR alpha=0.5 は最も悪い側の重み");
    params.cvar_alpha = 1.0;
    require(near(kadoka::insurance::insurance_coverage(pair, params), 0.12), "alpha=1 は重み付き平均");
    params.cvar_alpha = 0.5;

    const std::vector<AccidentCoverage> mixed = {hopeless_accident(0.3), viable_accident(0.5)};
    require(near(kadoka::insurance::uninsured_tail(mixed, params), 0.3), "有効な経路が無い事故の重みが無保険の尾部");

    const PremiumInputs premium{0.1, 0.2, 0.3, 0.4};
    require(near(kadoka::insurance::insurance_premium(premium), 1.0), "保険料は4成分の合計");

    const std::vector<AccidentCoverage> none;
    require(near(kadoka::insurance::insurance_coverage(none, params), 0.0), "事故なしの被覆は0");
    require(near(kadoka::insurance::uninsured_tail(none, params), 0.0), "事故なしの無保険は0");
}

// {
//   責務: [test_insured_score_and_selection: 保険つき評価の式と、無保険の大事故で負ける選択を検証する],
//   処理: [1: 式 主評価+λ被覆−μ保険料−ν無保険 を確かめる] [2: 同点は先頭を選ぶ] [3: 空は nullopt],
//   引数: [なし],
//   戻り値: [],
//   エラー: [失敗時 runtime_error]
// }
void test_insured_score_and_selection() {
    const InsuranceParams params;
    const PremiumInputs premium{0.1, 0.2, 0.3, 0.4};
    // 被覆 0.06（悪い側0.4を取る）、無保険 0.3 → 1 + 0.06 − 1.0 − 0.3 = −0.24
    const std::vector<AccidentCoverage> accidents = {hopeless_accident(0.3), viable_accident(0.5)};
    const InsuranceEvaluation eval = kadoka::insurance::evaluate_insurance(1.0, premium, accidents, params);
    require(near(eval.coverage, 0.06), "被覆の集約値");
    require(near(eval.uninsured_tail, 0.3), "無保険の尾部");
    require(near(eval.insured_score, -0.24), "保険つき評価の式");

    // 主評価が高くても、無保険の大事故を抱える候補は、保険の効く候補に負ける
    const InsuranceEvaluation risky = kadoka::insurance::evaluate_insurance(
        2.0, premium, std::vector<AccidentCoverage>{hopeless_accident(0.9)}, params);
    const InsuranceEvaluation insured = kadoka::insurance::evaluate_insurance(
        1.0, premium, std::vector<AccidentCoverage>{viable_accident(0.5)}, params);
    const std::vector<InsuranceEvaluation> candidates = {risky, insured};
    const std::optional<std::size_t> chosen = kadoka::insurance::select_insured(candidates);
    require(chosen.has_value() && *chosen == 1, "無保険の尾部が大きい候補は選ばない");

    const std::vector<InsuranceEvaluation> tie = {insured, insured};
    require(kadoka::insurance::select_insured(tie) == std::optional<std::size_t>(0), "同点は先頭");
    const std::vector<InsuranceEvaluation> none;
    require(!kadoka::insurance::select_insured(none).has_value(), "空は nullopt");
}

// {
//   責務: [test_invalid_inputs: 範囲外・非有限・合計超過の入力を invalid_argument で拒否することを検証する],
//   処理: [1: 事故の重み・確率・確からしさの範囲外を拒否する] [2: 重みの合計超過を拒否する] [3: パラメータ・保険料・主評価の不正を拒否する],
//   引数: [なし],
//   戻り値: [],
//   エラー: [失敗時 runtime_error]
// }
void test_invalid_inputs() {
    const InsuranceParams params;
    const PremiumInputs premium;
    AccidentCoverage bad_weight = viable_accident(-0.1);
    expect_invalid("負の重み", [&] { kadoka::insurance::accident_coverage(bad_weight, params); });

    AccidentCoverage bad_prob = viable_accident(0.5);
    bad_prob.routes[0].success_probability = 1.5;
    expect_invalid("成功確率の範囲外", [&] { kadoka::insurance::recovery_probability(bad_prob, params); });

    const std::vector<AccidentCoverage> too_heavy = {viable_accident(0.7), viable_accident(0.6)};
    expect_invalid("重みの合計が1超", [&] { kadoka::insurance::uninsured_tail(too_heavy, params); });

    InsuranceParams zero_routes;
    zero_routes.max_routes = 0;
    expect_invalid("経路数0", [&] { kadoka::insurance::recovery_diversity(viable_accident(0.5), zero_routes); });

    InsuranceParams zero_alpha;
    zero_alpha.cvar_alpha = 0.0;
    expect_invalid("alpha=0", [&] { kadoka::insurance::insurance_coverage({}, zero_alpha); });

    expect_invalid("負の保険料", [&] { kadoka::insurance::insurance_premium(PremiumInputs{-0.1, 0, 0, 0}); });
    expect_invalid("非有限の主評価", [&] {
        kadoka::insurance::evaluate_insurance(std::nan(""), premium, std::vector<AccidentCoverage>{}, params);
    });

    const std::vector<InsuranceEvaluation> nan_score = {InsuranceEvaluation{0, 0, 0, 0, std::nan("")}};
    expect_invalid("非有限の保険つき評価", [&] { kadoka::insurance::select_insured(nan_score); });
}

} // namespace

int main() {
    try {
        test_recovery_gain_and_diversity();
        test_coverage_and_false_insurance();
        test_aggregation_and_tail();
        test_insured_score_and_selection();
        test_invalid_inputs();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_insurance_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_insurance_test passed\n";
    return 0;
}
