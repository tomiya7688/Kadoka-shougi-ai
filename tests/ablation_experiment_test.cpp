#include "kadoka/ablation_experiment/ablation_experiment.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ablation_experiment::AblationCondition;
using kadoka::ablation_experiment::ConditionRun;
using kadoka::ablation_experiment::ElementEffect;
using kadoka::ablation_experiment::FactorEffect;
using kadoka::ablation_experiment::FactorialCondition;
using kadoka::ablation_experiment::FactorialRun;
using kadoka::ablation_experiment::FactorialSummary;
using kadoka::ablation_experiment::InteractionEffect;
using kadoka::ablation_experiment::is_valid_loop_progress;
using kadoka::ablation_experiment::kLoopStageCount;
using kadoka::ablation_experiment::kMaxFactorialFactors;
using kadoka::ablation_experiment::LoopStage;
using kadoka::ablation_experiment::make_factorial_conditions;
using kadoka::ablation_experiment::make_single_removal_conditions;
using kadoka::ablation_experiment::next_loop_stage;
using kadoka::ablation_experiment::summarize_ablation;
using kadoka::ablation_experiment::summarize_factorial;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を報告する]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの浮動小数が許容誤差内で等しいかを判定する]",
  "処理": "[1: 差の絶対値を許容誤差と比べる]",
  "引数": "[lhs: 比較値] [rhs: 比較値]",
  "戻り値": "[same: 許容誤差内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

/* {
  "責務": "[expect_throw: 処理が std::invalid_argument を送出することを確かめる]",
  "処理": "[1: 処理を実行する] [2: invalid_argument なら成功とする] [3: 送出が無い、または別の例外なら失敗とする]",
  "引数": "[name: 失敗時に表示する検査名] [action: 実行する処理]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待した例外が出ない場合は runtime_error]"
} */
void expect_throw(const std::string& name, const std::function<void()>& action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid_argument を期待しました: " + name);
}

/* {
  "責務": "[runs_of: 同じ条件・同じ性能値の実施結果を count 件作る補助]",
  "処理": "[1: 指定件数の ConditionRun を順に作る]",
  "引数": "[removed: 外した要素名（nullopt なら基準条件）] [score: 性能値] [count: 実施回数]",
  "戻り値": "[runs: 実施結果の列]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::vector<ConditionRun> runs_of(const std::optional<std::string>& removed, const double score,
                                  const std::size_t count) {
    std::vector<ConditionRun> runs;
    for (std::size_t i = 0; i < count; ++i)
        runs.push_back(ConditionRun{removed, score});
    return runs;
}

/* {
  "責務": "[test_conditions: 基準条件と一つだけ外した条件の列が正しく作られることを確かめる]",
  "処理": "[1: 3要素から基準を含む4条件ができることを確かめる] [2: 先頭が基準で全要素を持つことを確かめる] [3: 外した条件が入力順に、その要素だけ欠けることを確かめる] [4: 不正な要素集合が拒否されることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すると runtime_error]"
} */
void test_conditions() {
    const std::vector<std::string> elements = {"alpha", "beta", "gamma"};
    const auto conditions = make_single_removal_conditions(elements);
    require(conditions.size() == 4, "3要素から基準を含む4条件になる必要があります");

    require(!conditions[0].removed.has_value(), "先頭は基準条件である必要があります");
    require(conditions[0].enabled == elements, "基準条件は全要素を残す必要があります");

    for (std::size_t i = 0; i < elements.size(); ++i) {
        const AblationCondition& condition = conditions[i + 1];
        require(condition.removed == elements[i], "外す要素は入力順である必要があります");
        require(condition.enabled.size() == 2, "一つだけ外すと残りは2要素である必要があります");
        for (const std::string& element : condition.enabled)
            require(element != elements[i], "外した要素は残ってはいけません");
    }

    expect_throw("空の要素集合", [] { static_cast<void>(make_single_removal_conditions(std::vector<std::string>{})); });
    expect_throw("空の要素名",
                 [] { static_cast<void>(make_single_removal_conditions(std::vector<std::string>{"a", ""})); });
    expect_throw("重複した要素名",
                 [] { static_cast<void>(make_single_removal_conditions(std::vector<std::string>{"a", "b", "a"})); });
}

/* {
  "責務": "[test_drop_and_order: 低下量が基準との差で求まり、降順・同点は名前順に並ぶことを確かめる]",
  "処理": "[1: 基準の平均と外した条件の平均から低下量が求まることを確かめる] [2: 低下量の大きい順に並ぶことを確かめる] [3: 同点は名前の昇順になることを確かめる] [4: 性能を下げる要素の低下量が負になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すると runtime_error]"
} */
void test_drop_and_order() {
    const std::vector<std::string> elements = {"beta", "alpha", "gamma", "delta"};
    const auto conditions = make_single_removal_conditions(elements);

    // 基準の平均は 10（9 と 11）
    std::vector<ConditionRun> runs;
    auto add = [&runs](const std::optional<std::string>& removed, const std::vector<double>& scores) {
        for (const double score : scores)
            runs.push_back(ConditionRun{removed, score});
    };
    add(std::nullopt, {9.0, 11.0});
    add(std::string("alpha"), {4.0, 6.0}); // 平均 5 → 低下量 5
    add(std::string("beta"), {8.0, 8.0});  // 平均 8 → 低下量 2
    add(std::string("gamma"), {12.0});     // 平均 12 → 低下量 -2（性能を下げる要素）
    add(std::string("delta"), {8.0});      // 平均 8 → 低下量 2（beta と同点）

    const auto effects = summarize_ablation(conditions, runs);
    require(effects.size() == 4, "外した要素ごとに1件ずつ集計される必要があります");

    require(effects[0].element == "alpha" && near(effects[0].drop, 5.0) && effects[0].runs == 2,
            "最大の低下量は alpha の 5 で、回数は 2 である必要があります");
    // 同点（2.0）は名前の昇順なので beta が delta より先に並ぶ
    require(effects[1].element == "beta" && near(effects[1].drop, 2.0) && effects[1].runs == 2,
            "同点は名前の昇順で beta が先である必要があります");
    require(effects[2].element == "delta" && near(effects[2].drop, 2.0) && effects[2].runs == 1,
            "同点の次は delta で、回数は 1 である必要があります");
    require(effects[3].element == "gamma" && near(effects[3].drop, -2.0),
            "性能を下げる要素の低下量は負になる必要があります");
}

/* {
  "責務": "[test_invalid_runs: 欠測・未知の条件・非有限値・条件の不備が拒否されることを確かめる]",
  "処理": "[1: 基準条件の実施が無い場合を拒否する] [2: 外した条件の実施が無い場合を拒否する] [3: 未知の条件を指す実施結果を拒否する] [4: 非有限の性能値を拒否する] [5: 基準条件の重複と外した要素名の重複を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すると runtime_error]"
} */
void test_invalid_runs() {
    const std::vector<std::string> elements = {"alpha", "beta"};
    const auto conditions = make_single_removal_conditions(elements);

    expect_throw("基準条件の実施が無い",
                 [&] { static_cast<void>(summarize_ablation(conditions, std::vector<ConditionRun>{})); });

    std::vector<ConditionRun> base_and_alpha = runs_of(std::nullopt, 10.0, 2);
    for (const ConditionRun& run : runs_of(std::string("alpha"), 7.0, 1))
        base_and_alpha.push_back(run);
    expect_throw("外した条件の実施が無い", [&] { static_cast<void>(summarize_ablation(conditions, base_and_alpha)); });

    std::vector<ConditionRun> unknown = base_and_alpha;
    for (const ConditionRun& run : runs_of(std::string("zeta"), 7.0, 1))
        unknown.push_back(run);
    expect_throw("未知の条件を指す実施結果", [&] { static_cast<void>(summarize_ablation(conditions, unknown)); });

    std::vector<ConditionRun> non_finite = base_and_alpha;
    non_finite.push_back(ConditionRun{std::string("beta"), std::numeric_limits<double>::quiet_NaN()});
    expect_throw("非有限の性能値", [&] { static_cast<void>(summarize_ablation(conditions, non_finite)); });

    std::vector<AblationCondition> two_baselines = conditions;
    two_baselines.push_back(AblationCondition{std::nullopt, {}});
    expect_throw("基準条件の重複", [&] { static_cast<void>(summarize_ablation(two_baselines, base_and_alpha)); });

    std::vector<AblationCondition> duplicated = conditions;
    duplicated.push_back(AblationCondition{std::string("alpha"), {"beta"}});
    expect_throw("外した要素の重複", [&] { static_cast<void>(summarize_ablation(duplicated, base_and_alpha)); });
}

/* {
  "責務": "[test_run_count: 実施回数が要素ごとに数えられ、基準の複数回が平均に使われることを確かめる]",
  "処理": "[1: 基準の回数が平均に使われ、外した要素の回数が記録されることを確かめる] [2: 回数の合計が入力の件数と一致することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すると runtime_error]"
} */
void test_run_count() {
    const std::vector<std::string> elements = {"alpha", "beta"};
    const auto conditions = make_single_removal_conditions(elements);

    std::vector<ConditionRun> runs = runs_of(std::nullopt, 3.0, 3);
    for (const ConditionRun& run : runs_of(std::string("alpha"), 1.0, 3))
        runs.push_back(run);
    for (const ConditionRun& run : runs_of(std::string("beta"), 3.0, 1))
        runs.push_back(run);

    const auto effects = summarize_ablation(conditions, runs);
    require(effects.size() == 2, "2要素の集計が必要です");
    require(effects[0].element == "alpha" && near(effects[0].drop, 2.0) && effects[0].runs == 3,
            "alpha の低下量は 3 − 1 = 2、回数は 3 である必要があります");
    require(effects[1].element == "beta" && near(effects[1].drop, 0.0) && effects[1].runs == 1,
            "beta の低下量は 0、回数は 1 である必要があります");

    std::size_t total = 0;
    for (const ElementEffect& effect : effects)
        total += effect.runs;
    require(total == 4, "外した条件の回数の合計が一致する必要があります");
}

/* {
  "責務": "[test_factorial_conditions: 要因実験の全組み合わせが標準順に作られることを確かめる]",
  "処理": "[1: 2要素から4条件ができ、番号順（ビット j が要素 j の有効）になることを確かめる] [2: 3要素から8条件ができ、有効な要素名が入力順に並ぶことを確かめる] [3: 不正な要素集合（1要素・空の名前・重複・上限超え）が拒否されることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すると runtime_error]"
} */
void test_factorial_conditions() {
    const std::vector<std::string> two = {"alpha", "beta"};
    const auto conditions = make_factorial_conditions(two);
    require(conditions.size() == 4, "2要素から4条件になる必要があります");
    require(conditions[0].levels == std::vector<bool>({false, false}) && conditions[0].enabled.empty(),
            "番号0は全て無効である必要があります");
    require(conditions[1].levels == std::vector<bool>({true, false}) &&
                conditions[1].enabled == std::vector<std::string>({"alpha"}),
            "番号1は alpha のみ有効である必要があります");
    require(conditions[2].levels == std::vector<bool>({false, true}) &&
                conditions[2].enabled == std::vector<std::string>({"beta"}),
            "番号2は beta のみ有効である必要があります");
    require(conditions[3].enabled == two, "番号3は全て有効である必要があります");

    const std::vector<std::string> three = {"a", "b", "c"};
    const auto eight = make_factorial_conditions(three);
    require(eight.size() == 8, "3要素から8条件になる必要があります");
    require(eight[5].enabled == std::vector<std::string>({"a", "c"}), "番号5は a と c が有効である必要があります");

    expect_throw("1要素", [] { static_cast<void>(make_factorial_conditions(std::vector<std::string>{"a"})); });
    expect_throw("空の名前", [] { static_cast<void>(make_factorial_conditions(std::vector<std::string>{"a", ""})); });
    expect_throw("重複した名前",
                 [] { static_cast<void>(make_factorial_conditions(std::vector<std::string>{"a", "a"})); });
    std::vector<std::string> too_many;
    for (std::size_t i = 0; i <= kMaxFactorialFactors; ++i)
        too_many.push_back("f" + std::to_string(i));
    expect_throw("上限超えの要素数", [&] { static_cast<void>(make_factorial_conditions(too_many)); });
}

/* {
  "責務": "[test_factorial_interaction: 2要素の主効果と交互作用が既知の値どおりに求まることを確かめる]",
  "処理": "[1: 組み合わせの平均（00=1, 10=3, 01=2, 11=8）から主効果 4 と 3 を確かめる] [2: 交互作用が 2 になることを確かめる] [3: 同じ組み合わせの複数回実施が平均されることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すると runtime_error]"
} */
void test_factorial_interaction() {
    const std::vector<std::string> factors = {"alpha", "beta"};
    auto add = [](std::vector<FactorialRun>& runs, const bool a, const bool b, const double score) {
        runs.push_back(FactorialRun{std::vector<bool>{a, b}, score});
    };
    std::vector<FactorialRun> runs;
    add(runs, false, false, 1.0);
    add(runs, true, false, 3.0);
    add(runs, false, true, 2.0);
    add(runs, true, true, 7.0); // 11 は 7 と 9 の平均 8
    add(runs, true, true, 9.0);

    const FactorialSummary summary = summarize_factorial(factors, runs);
    require(summary.main_effects.size() == 2, "主効果は要素ごとに1件である必要があります");
    require(summary.main_effects[0].factor == "alpha" && near(summary.main_effects[0].effect, 4.0),
            "alpha の主効果は 4 である必要があります");
    require(summary.main_effects[1].factor == "beta" && near(summary.main_effects[1].effect, 3.0),
            "beta の主効果は 3 である必要があります");
    require(summary.interactions.size() == 1, "2要素の交互作用は1件である必要があります");
    require(summary.interactions[0].first == "alpha" && summary.interactions[0].second == "beta" &&
                near(summary.interactions[0].effect, 2.0),
            "交互作用は 2 である必要があります");
}

/* {
  "責務": "[test_factorial_additive: 加法モデルでは交互作用が 0 で、主効果が重みに一致することを確かめる]",
  "処理": "[1: 3要素の全組み合わせで、性能を有効な要素の重みの和として実施結果を作る] [2: 主効果が重み（1, 2, 4）に一致することを確かめる] [3: 交互作用が全て 0 になることを確かめる] [4: 実施されていない組み合わせと不正な入力が拒否されることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すると runtime_error]"
} */
void test_factorial_additive() {
    const std::vector<std::string> factors = {"a", "b", "c"};
    const std::vector<double> weights = {1.0, 2.0, 4.0};
    const auto conditions = make_factorial_conditions(factors);

    std::vector<FactorialRun> runs;
    for (const FactorialCondition& condition : conditions) {
        double score = 0.0;
        for (std::size_t j = 0; j < factors.size(); ++j) {
            if (condition.levels[j])
                score += weights[j];
        }
        runs.push_back(FactorialRun{condition.levels, score});
    }

    const FactorialSummary summary = summarize_factorial(factors, runs);
    require(summary.main_effects.size() == 3, "主効果は3件である必要があります");
    for (std::size_t j = 0; j < factors.size(); ++j) {
        require(summary.main_effects[j].factor == factors[j] && near(summary.main_effects[j].effect, weights[j]),
                "主効果が重みに一致する必要があります");
    }
    require(summary.interactions.size() == 3, "3要素の組は3件の交互作用になる必要があります");
    for (const InteractionEffect& interaction : summary.interactions)
        require(near(interaction.effect, 0.0), "加法モデルの交互作用は 0 である必要があります");

    std::vector<FactorialRun> missing = runs;
    missing.pop_back();
    expect_throw("実施されていない組み合わせ", [&] { static_cast<void>(summarize_factorial(factors, missing)); });

    std::vector<FactorialRun> wrong_size = runs;
    wrong_size[0].levels.push_back(true);
    expect_throw("有効フラグ数の不一致", [&] { static_cast<void>(summarize_factorial(factors, wrong_size)); });

    std::vector<FactorialRun> non_finite = runs;
    non_finite[0].score = std::numeric_limits<double>::infinity();
    expect_throw("非有限の性能値", [&] { static_cast<void>(summarize_factorial(factors, non_finite)); });
}

/* {
  "責務": "[test_loop_stages: loop の段階の順序の判定と、次の段階の求め方を検証する]",
  "処理": "[1: 空の列から先頭の段階が求まることを確かめる] [2: 途中まで・全段階完了の列を確かめる] [3: 飛ばし・入れ替え・重複・超過を拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検証が失敗すると runtime_error]"
} */
void test_loop_stages() {
    const std::vector<LoopStage> order = {
        LoopStage::HypothesisConfig, LoopStage::TrainBuild,     LoopStage::FixedBenchmark,
        LoopStage::LeagueMatches,    LoopStage::ComputeLatency, LoopStage::ConfidenceCalibration,
        LoopStage::ResultRegistry,
    };
    require(kLoopStageCount == order.size(), "段階数が loop の段階の並びと一致しません");

    // 空の列: 先頭の段階から始まる
    const std::vector<LoopStage> none;
    require(is_valid_loop_progress(none), "空の列が順序どおりと判定されません");
    require(next_loop_stage(none) == LoopStage::HypothesisConfig, "空の列の次の段階が先頭ではありません");

    // 途中まで: 次の段階を返す
    const std::vector<LoopStage> prefix(order.begin(), order.begin() + 3);
    require(is_valid_loop_progress(prefix), "順序どおりの途中までが不正と判定されました");
    require(next_loop_stage(prefix) == LoopStage::LeagueMatches, "途中までの次の段階が一致しません");

    // 全段階完了: 次は無い
    require(is_valid_loop_progress(order), "全段階の列が順序どおりと判定されません");
    require(!next_loop_stage(order).has_value(), "全段階完了なのに次の段階があります");

    // 段階の飛ばし・入れ替え・重複・超過は不正
    const std::vector<LoopStage> skipped = {LoopStage::HypothesisConfig, LoopStage::FixedBenchmark};
    const std::vector<LoopStage> swapped = {LoopStage::TrainBuild, LoopStage::HypothesisConfig};
    const std::vector<LoopStage> repeated = {LoopStage::HypothesisConfig, LoopStage::HypothesisConfig};
    std::vector<LoopStage> too_long = order;
    too_long.push_back(LoopStage::ResultRegistry);
    require(!is_valid_loop_progress(skipped), "段階を飛ばした列が不正と判定されません");
    require(!is_valid_loop_progress(swapped), "順序を入れ替えた列が不正と判定されません");
    require(!is_valid_loop_progress(repeated), "同じ段階を重ねた列が不正と判定されません");
    require(!is_valid_loop_progress(too_long), "段階数を超える列が不正と判定されません");
    expect_throw("段階の飛ばし", [&] { static_cast<void>(next_loop_stage(skipped)); });
    expect_throw("順序の入れ替え", [&] { static_cast<void>(next_loop_stage(swapped)); });
    expect_throw("段階の重複", [&] { static_cast<void>(next_loop_stage(repeated)); });
    expect_throw("段階数の超過", [&] { static_cast<void>(next_loop_stage(too_long)); });
}

} // namespace

int main() {
    try {
        test_conditions();
        test_drop_and_order();
        test_invalid_runs();
        test_run_count();
        test_factorial_conditions();
        test_factorial_interaction();
        test_factorial_additive();
        test_loop_stages();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "ablation_experiment_test: ok\n";
    return 0;
}
