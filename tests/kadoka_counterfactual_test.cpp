#include "kadoka/counterfactual/counterfactual_eval.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::counterfactual::aggregate_unplayed_value;
using kadoka::counterfactual::CandidateEvaluation;
using kadoka::counterfactual::counterfactual_weight;
using kadoka::counterfactual::CounterfactualRecord;
using kadoka::counterfactual::kSourceCounterfactual;
using kadoka::counterfactual::TargetConfig;
using kadoka::counterfactual::to_training_targets;
using kadoka::counterfactual::validate_record;

// {
//   責務: [expect: 条件が偽なら失敗として終了する],
//   処理: [1: 条件を確認する] [2: 偽なら標準エラーへ出して終了する],
//   引数: [condition: 確認する条件] [message: 失敗時の説明],
//   戻り値: []
// }
void expect(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

// {
//   責務: [near: 二つの実数がほぼ等しいか確認する],
//   処理: [1: 差の絶対値が許容誤差以下か比べる],
//   引数: [a: 比較する値] [b: 比較する値] [tolerance: 許容誤差],
//   戻り値: [一致とみなせるならtrue]
// }
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

// {
//   責務: [expect_invalid: 関数が invalid_argument を投げることを確認する],
//   処理: [1: 関数を呼ぶ] [2: invalid_argument なら成功、他は失敗として扱う],
//   引数: [action: 呼び出す処理] [message: 失敗時の説明],
//   戻り値: []
// }
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    expect(false, message);
}

// {
//   責務: [make_evaluation: 有効な候補手の評価を作る],
//   処理: [1: 指定された手・推定結果・信頼度・不確かさ・探索量を入れる],
//   引数: [action: 候補手] [value: 推定の結果] [confidence: 信頼度] [uncertainty: 不確かさ] [budget: 探索量],
//   戻り値: [有効な評価]
// }
CandidateEvaluation make_evaluation(const std::string& action, const double value, const double confidence,
                                    const double uncertainty, const std::size_t budget = 100) {
    CandidateEvaluation evaluation;
    evaluation.candidate_action = action;
    evaluation.estimated_return = value;
    evaluation.uncertainty = uncertainty;
    evaluation.estimator = "search";
    evaluation.confidence = confidence;
    evaluation.search_budget = budget;
    return evaluation;
}

// {
//   責務: [make_record: 実際に指した手と指さなかった候補を持つ有効な記録を作る],
//   処理: [1: 局面と実際に指した手を設定する] [2: 指さなかった候補を与えられた順に加える],
//   引数: [observed: 実際に指した手の評価] [unplayed: 指さなかった候補の評価],
//   戻り値: [評価記録]
// }
CounterfactualRecord make_record(const CandidateEvaluation& observed,
                                 const std::vector<CandidateEvaluation>& unplayed) {
    CounterfactualRecord record;
    record.position_sfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
    record.observed_action = observed;
    record.unplayed_candidates = unplayed;
    return record;
}

// {
//   責務: [test_weight_formula: 重みが信頼度に比例し不確かさに反比例することを検証する],
//   処理: [1: 信頼度0.8・不確かさ0.25の重みを確認する] [2: 不確かさが大きいほど重みが小さいことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_weight_formula() {
    expect(near(counterfactual_weight(make_evaluation("7g7f", 0.0, 0.8, 0.25)), 0.64),
           "weight must be confidence / (1 + uncertainty)");
    expect(counterfactual_weight(make_evaluation("7g7f", 0.0, 0.8, 0.0)) >
               counterfactual_weight(make_evaluation("7g7f", 0.0, 0.8, 0.5)),
           "larger uncertainty must lower the weight");
}

// {
//   責務: [test_aggregate_weighted_mean: 指さなかった候補だけを重み付き平均で集計することを検証する],
//   処理: [1: 2件の指さなかった候補の重み付き平均を確認する] [2: 実際に指した手の値が集計に入らないことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_aggregate_weighted_mean() {
    // 重みは 0.64 と 0.4。平均は (0.64 * 0.5 + 0.4 * -0.5) / 1.04
    const auto record = make_record(make_evaluation("2g2f", 1.0, 0.9, 0.0),
                                    {make_evaluation("7g7f", 0.5, 0.8, 0.25), make_evaluation("3c3d", -0.5, 0.4, 0.0)});
    const auto value = aggregate_unplayed_value(record);
    expect(value.has_value, "aggregate must have a value when weights are positive");
    expect(value.count == 2, "count must equal the number of unplayed candidates");
    expect(near(value.total_weight, 1.04), "total weight must be the sum of candidate weights");
    expect(near(value.weighted_return, 0.12 / 1.04), "weighted return must be the weighted mean");
}

// {
//   責務: [test_aggregate_without_values: 指さなかった候補が無い場合と重みが0の場合に値なしとなることを検証する],
//   処理: [1: 指さなかった候補が無い記録を確認する] [2: 信頼度0の候補だけの記録を確認する],
//   引数: [],
//   戻り値: []
// }
void test_aggregate_without_values() {
    const auto empty = aggregate_unplayed_value(make_record(make_evaluation("2g2f", 1.0, 0.9, 0.0), {}));
    expect(!empty.has_value && empty.count == 0, "no unplayed candidates must give no value");

    const auto zero = aggregate_unplayed_value(
        make_record(make_evaluation("2g2f", 1.0, 0.9, 0.0), {make_evaluation("7g7f", 0.7, 0.0, 0.0)}));
    expect(!zero.has_value && zero.count == 1, "zero-weight candidates must give no value");
}

// {
//   責務: [test_hindsight_is_not_used: 事後結果が推定の集計と教師の値に影響しないことを検証する],
//   処理: [1: 事後結果の有無を変えた記録の集計結果が同じことを確認する] [2: 教師の値が推定の結果のままであることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_hindsight_is_not_used() {
    auto plain = make_evaluation("7g7f", 0.5, 0.8, 0.25);
    auto with_hindsight = plain;
    with_hindsight.hindsight_result = -1;

    const auto a = aggregate_unplayed_value(make_record(make_evaluation("2g2f", 0.0, 0.9, 0.0), {plain}));
    const auto b = aggregate_unplayed_value(make_record(make_evaluation("2g2f", 0.0, 0.9, 0.0), {with_hindsight}));
    expect(near(a.weighted_return, b.weighted_return), "hindsight_result must not change the aggregate");

    const auto conversion =
        to_training_targets(make_record(make_evaluation("2g2f", 0.0, 0.9, 0.0), {with_hindsight}), TargetConfig{});
    expect(conversion.targets.size() == 1, "candidate must be converted");
    expect(near(conversion.targets[0].target_return, 0.5), "target must keep the estimated return, not hindsight");
}

// {
//   責務: [test_invalid_evaluations_are_rejected: 不確かさの省略や範囲外の値など不正な評価を拒否することを検証する],
//   処理: [1: 不確かさが省略された評価を拒否する] [2: 不確かさと推定の結果の範囲外・非有限値を拒否する] [3: 信頼度・探索量・事後結果・空の項目を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_invalid_evaluations_are_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto observed = make_evaluation("2g2f", 0.0, 0.9, 0.0);

    auto missing = make_evaluation("7g7f", 0.1, 0.8, 0.1);
    missing.uncertainty = std::nullopt;
    expect_invalid([&] { validate_record(make_record(observed, {missing})); }, "missing uncertainty must be rejected");

    expect_invalid([&] { validate_record(make_record(observed, {make_evaluation("7g7f", 0.1, 0.8, nan)})); },
                   "NaN uncertainty must be rejected");
    expect_invalid([&] { validate_record(make_record(observed, {make_evaluation("7g7f", 0.1, 0.8, -0.1)})); },
                   "negative uncertainty must be rejected");
    expect_invalid([&] { validate_record(make_record(observed, {make_evaluation("7g7f", 1.5, 0.8, 0.1)})); },
                   "estimated_return above 1 must be rejected");
    expect_invalid([&] { validate_record(make_record(observed, {make_evaluation("7g7f", nan, 0.8, 0.1)})); },
                   "NaN estimated_return must be rejected");
    expect_invalid([&] { validate_record(make_record(observed, {make_evaluation("7g7f", 0.1, 1.2, 0.1)})); },
                   "confidence above 1 must be rejected");
    expect_invalid([&] { validate_record(make_record(observed, {make_evaluation("7g7f", 0.1, 0.8, 0.1, 0)})); },
                   "zero search_budget must be rejected");

    auto bad_hindsight = make_evaluation("7g7f", 0.1, 0.8, 0.1);
    bad_hindsight.hindsight_result = 2;
    expect_invalid([&] { validate_record(make_record(observed, {bad_hindsight})); },
                   "hindsight_result outside -1, 0, 1 must be rejected");

    auto no_estimator = make_evaluation("7g7f", 0.1, 0.8, 0.1);
    no_estimator.estimator = "";
    expect_invalid([&] { validate_record(make_record(observed, {no_estimator})); }, "empty estimator must be rejected");

    CounterfactualRecord no_position = make_record(observed, {make_evaluation("7g7f", 0.1, 0.8, 0.1)});
    no_position.position_sfen = "";
    expect_invalid([&] { validate_record(no_position); }, "empty position_sfen must be rejected");
}

// {
//   責務: [test_duplicate_actions_are_rejected: 実際に指した手と指さなかった候補の重複を拒否することを検証する],
//   処理: [1: 指さなかった候補に実際に指した手を含む記録を拒否する] [2: 指さなかった候補同士の重複を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_duplicate_actions_are_rejected() {
    const auto observed = make_evaluation("2g2f", 0.0, 0.9, 0.0);
    expect_invalid([&] { validate_record(make_record(observed, {make_evaluation("2g2f", 0.1, 0.8, 0.1)})); },
                   "unplayed candidate equal to observed action must be rejected");
    expect_invalid(
        [&] {
            validate_record(make_record(
                observed, {make_evaluation("7g7f", 0.1, 0.8, 0.1), make_evaluation("7g7f", 0.2, 0.7, 0.1)}));
        },
        "repeated unplayed candidates must be rejected");
}

// {
//   責務: [test_conversion_thresholds: 採用条件の境界と捨てた件数を検証する],
//   処理: [1: 境界値（信頼度・不確かさ・探索量）ちょうどの候補が採用されることを確認する] [2: 条件を外れた候補が捨てられ件数に入ることを確認する] [3: 実際に指した手が教師に入らないことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_conversion_thresholds() {
    TargetConfig config;
    config.min_confidence = 0.5;
    config.max_uncertainty = 0.5;
    config.min_search_budget = 10;

    const auto record = make_record(make_evaluation("2g2f", 0.9, 0.99, 0.0),
                                    {make_evaluation("7g7f", 0.3, 0.5, 0.5, 10),  // 境界値ちょうど: 採用
                                     make_evaluation("3c3d", 0.3, 0.49, 0.1, 10), // 信頼度不足
                                     make_evaluation("8c8d", 0.3, 0.9, 0.51, 10), // 不確かさ超過
                                     make_evaluation("4c4d", 0.3, 0.9, 0.1, 9)}); // 探索量不足
    const auto conversion = to_training_targets(record, config);
    expect(conversion.targets.size() == 1, "only the boundary candidate must be converted");
    expect(conversion.rejected == 3, "three candidates must be counted as rejected");
    expect(conversion.targets[0].candidate_action == "7g7f", "converted candidate must be the unplayed one");
    expect(conversion.targets[0].source == kSourceCounterfactual, "source must be counterfactual");
    expect(near(conversion.targets[0].weight, 0.5 / 1.5), "weight must be confidence / (1 + uncertainty)");
    expect(near(conversion.targets[0].uncertainty, 0.5), "uncertainty must be kept on the target");
    expect(near(conversion.targets[0].target_return, 0.3), "target must keep the estimated return");
    for (const auto& target : conversion.targets)
        expect(target.candidate_action != "2g2f", "observed action must never become a counterfactual target");
}

// {
//   責務: [test_invalid_config_is_rejected: 採用条件の範囲外の値を拒否することを検証する],
//   処理: [1: 最低信頼度の範囲外を拒否する] [2: 最大不確かさの非有限値を拒否する] [3: 最低探索量0を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_invalid_config_is_rejected() {
    const auto record = make_record(make_evaluation("2g2f", 0.0, 0.9, 0.0), {make_evaluation("7g7f", 0.1, 0.8, 0.1)});
    TargetConfig high_confidence;
    high_confidence.min_confidence = 1.5;
    expect_invalid([&] { to_training_targets(record, high_confidence); }, "min_confidence above 1 must be rejected");

    TargetConfig nan_uncertainty;
    nan_uncertainty.max_uncertainty = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { to_training_targets(record, nan_uncertainty); }, "NaN max_uncertainty must be rejected");

    TargetConfig zero_budget;
    zero_budget.min_search_budget = 0;
    expect_invalid([&] { to_training_targets(record, zero_budget); }, "zero min_search_budget must be rejected");
}

} // namespace

int main() {
    test_weight_formula();
    test_aggregate_weighted_mean();
    test_aggregate_without_values();
    test_hindsight_is_not_used();
    test_invalid_evaluations_are_rejected();
    test_duplicate_actions_are_rejected();
    test_conversion_thresholds();
    test_invalid_config_is_rejected();
    std::cout << "kadoka_counterfactual_test: ok\n";
    return 0;
}
