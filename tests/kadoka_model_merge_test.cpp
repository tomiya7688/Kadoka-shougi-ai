#include "kadoka/model_merge/model_merge.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

using kadoka::model_merge::CombinationMethod;
using kadoka::model_merge::InterferenceFinding;
using kadoka::model_merge::ParameterSet;
using kadoka::model_merge::SpecialistScore;

/* {
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件がfalse" }
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "near": "2つの実数が許容誤差内で等しいかを検査する" },
  "引数": { "actual": "実際の値", "expected": "期待値" },
  "戻り値": { "equal": "誤差1e-12以内ならtrue" }
} */
bool near(const double actual, const double expected) {
    return std::fabs(actual - expected) < 1e-12;
}

/* {
  "責務": { "expect_invalid_argument": "処理がstd::invalid_argumentで拒否されることを検証する" },
  "処理": ["処理を実行する", "invalid_argumentが出れば成功とする", "出なければ失敗とする"],
  "引数": { "action": "検証する処理", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "例外が出ない、または別の例外" }
} */
template <typename Action> void expect_invalid_argument(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": { "make_set": "1つの層の重みを持つParameterSetを作る" },
  "引数": { "values": "層の重み" },
  "戻り値": { "set": "層名 w の重み" }
} */
ParameterSet make_set(const std::vector<double>& values) {
    return ParameterSet{{"w", values}};
}

/* {
  "責務": { "test_task_vector": "タスクベクトルが specialist - base になることと、層構成の拒否を検査する" },
  "処理": ["差分を確認する", "層名が違う時に拒否することを確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_task_vector() {
    const ParameterSet base = make_set({1.0, 2.0});
    const ParameterSet specialist = make_set({2.0, 0.5});
    const ParameterSet tau = kadoka::model_merge::task_vector(base, specialist);
    check(near(tau.at("w")[0], 1.0) && near(tau.at("w")[1], -1.5), "task vector must be specialist - base");

    const ParameterSet renamed{{"v", {1.0, 2.0}}};
    expect_invalid_argument([&] { (void)kadoka::model_merge::task_vector(base, renamed); },
                            "different parameter names must be rejected");
    expect_invalid_argument([&] { (void)kadoka::model_merge::task_vector(base, make_set({1.0})); },
                            "different sizes must be rejected");
}

/* {
  "責務": { "test_uniform_merge_is_average": "係数1/Nの統合が、specialistの重みの平均と一致することを検査する" },
  "処理": ["係数の合計が1であることを確認する", "統合結果が平均と一致することを確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_uniform_merge_is_average() {
    const ParameterSet base = make_set({1.0, 2.0});
    const std::vector<ParameterSet> specialists{make_set({2.0, 2.0}), make_set({4.0, 0.0})};
    const std::vector<double> coefficients = kadoka::model_merge::uniform_coefficients(specialists.size());
    check(near(coefficients[0] + coefficients[1], 1.0), "uniform coefficients must sum to 1");

    const ParameterSet merged = kadoka::model_merge::merge_task_arithmetic(base, specialists, coefficients);
    // 平均は (2+4)/2 = 3 と (2+0)/2 = 1
    check(near(merged.at("w")[0], 3.0) && near(merged.at("w")[1], 1.0),
          "uniform task arithmetic must equal the mean of the specialists");
}

/* {
  "責務": { "test_single_full_coefficient": "1つのspecialistに係数1を与えると、そのspecialistの重みに一致することを検査する" },
  "処理": ["統合結果がspecialistと一致することを確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_single_full_coefficient() {
    const ParameterSet base = make_set({0.0, 1.0});
    const std::vector<ParameterSet> specialists{make_set({0.5, -1.0})};
    const std::vector<double> coefficients{1.0};
    const ParameterSet merged = kadoka::model_merge::merge_task_arithmetic(base, specialists, coefficients);
    check(near(merged.at("w")[0], 0.5) && near(merged.at("w")[1], -1.0),
          "coefficient 1 with one specialist must reproduce it");
}

/* {
  "責務": { "test_merge_rejects_invalid_input": "統合の不正入力（個数・係数の範囲・非有限・層構成）を拒否することを検査する" },
  "処理": ["specialistが0件、係数の数不一致、係数の範囲外、NaN、層構成の不一致を順に確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_merge_rejects_invalid_input() {
    const ParameterSet base = make_set({1.0});
    const std::vector<ParameterSet> none;
    const std::vector<double> none_coefficients;
    expect_invalid_argument([&] { (void)kadoka::model_merge::merge_task_arithmetic(base, none, none_coefficients); },
                            "zero specialists must be rejected");

    const std::vector<ParameterSet> one{make_set({2.0})};
    const std::vector<double> two_coefficients{0.5, 0.5};
    expect_invalid_argument([&] { (void)kadoka::model_merge::merge_task_arithmetic(base, one, two_coefficients); },
                            "coefficient count mismatch must be rejected");

    const std::vector<double> over{1.5};
    expect_invalid_argument([&] { (void)kadoka::model_merge::merge_task_arithmetic(base, one, over); },
                            "coefficient above 1 must be rejected");

    const std::vector<double> nan{std::nan("")};
    expect_invalid_argument([&] { (void)kadoka::model_merge::merge_task_arithmetic(base, one, nan); },
                            "NaN coefficient must be rejected");

    const std::vector<ParameterSet> nan_specialist{make_set({std::nan("")})};
    const std::vector<double> one_coefficient{0.5};
    expect_invalid_argument(
        [&] { (void)kadoka::model_merge::merge_task_arithmetic(base, nan_specialist, one_coefficient); },
        "NaN parameter must be rejected");

    expect_invalid_argument([&] { (void)kadoka::model_merge::uniform_coefficients(0); },
                            "zero specialist count must be rejected");
}

/* {
  "責務": { "test_ensemble_and_selector": "アンサンブルの平均とMeta-selectorの選択（同点は先頭）を検査する" },
  "処理": ["policyの平均を確認する", "最大と同点の選択を確認する", "空と非有限の拒否を確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_ensemble_and_selector() {
    const std::vector<std::vector<double>> outputs{{0.2, 0.8}, {0.4, 0.6}};
    const std::vector<double> average = kadoka::model_merge::ensemble_average(outputs);
    check(near(average[0], 0.3) && near(average[1], 0.7), "ensemble must average each element");

    const std::vector<std::vector<double>> mismatched{{0.2}, {0.4, 0.6}};
    expect_invalid_argument([&] { (void)kadoka::model_merge::ensemble_average(mismatched); },
                            "mismatched output sizes must be rejected");

    const std::vector<double> scores{0.1, 0.5, 0.5};
    check(kadoka::model_merge::select_specialist(scores) == 1, "ties must select the first maximum");

    const std::vector<double> none;
    expect_invalid_argument([&] { (void)kadoka::model_merge::select_specialist(none); },
                            "empty selector scores must be rejected");
    const std::vector<double> nan{std::nan(""), 0.1};
    expect_invalid_argument([&] { (void)kadoka::model_merge::select_specialist(nan); },
                            "NaN selector score must be rejected");
}

/* {
  "責務": { "test_forward_passes": "3方式のforward回数と不正な個数の拒否を検査する" },
  "処理": ["merge は1、ensemble は個数、meta-selector は選択器と1の合計になることを確認する"],
  "引数": {},
  "戻り値": {}
} */
void test_forward_passes() {
    check(kadoka::model_merge::forward_passes(CombinationMethod::kMerge, 3, 1) == 1,
          "merge must cost one forward pass");
    check(kadoka::model_merge::forward_passes(CombinationMethod::kEnsemble, 3, 1) == 3,
          "ensemble must cost one pass per specialist");
    check(kadoka::model_merge::forward_passes(CombinationMethod::kMetaSelector, 3, 1) == 2,
          "meta-selector must cost selector plus one specialist pass");
    expect_invalid_argument([] { (void)kadoka::model_merge::forward_passes(CombinationMethod::kEnsemble, 0, 1); },
                            "zero specialists must be rejected");
}

/* {
  "責務": { "test_interference_detection": "許容幅に対する破壊的干渉の判定と、再評価の欠落の拒否を検査する" },
  "処理": [
    "許容幅を超える低下を破壊的干渉とすることを確認する",
    "許容幅内の低下と改善は破壊的干渉としないことを確認する",
    "統合後の再評価が無い時に拒否することを確認する"
  ],
  "引数": {},
  "戻り値": {}
} */
void test_interference_detection() {
    const std::vector<SpecialistScore> scores{
        {.specialist = "opening", .standalone = 0.6, .after_merge = 0.5},
        {.specialist = "endgame", .standalone = 0.6, .after_merge = 0.59},
        {.specialist = "defensive", .standalone = 0.5, .after_merge = 0.7},
    };
    const std::vector<InterferenceFinding> findings =
        kadoka::model_merge::detect_destructive_interference(scores, 0.02);
    check(findings.size() == 3, "one finding per specialist is required");
    check(findings[0].destructive && near(findings[0].delta, -0.1), "drop beyond tolerance must be destructive");
    check(!findings[1].destructive && near(findings[1].delta, -0.01), "drop within tolerance is not destructive");
    check(!findings[2].destructive && near(findings[2].delta, 0.2), "improvement is not destructive");

    const std::vector<SpecialistScore> missing{
        {.specialist = "opening", .standalone = 0.6, .after_merge = std::nullopt}};
    expect_invalid_argument([&] { (void)kadoka::model_merge::detect_destructive_interference(missing, 0.02); },
                            "missing re-evaluation must be rejected");
    expect_invalid_argument([&] { (void)kadoka::model_merge::detect_destructive_interference(scores, -0.1); },
                            "negative tolerance must be rejected");
}

/* {
  "責務": { "test_coefficient_adjustment": "判定結果に応じた係数の調整と、係数0からの回復を検査する" },
  "処理": [
    "破壊的干渉の係数が小さくなることを確認する",
    "改善の係数が1へ近づくことを確認する",
    "許容幅内の係数が変わらないことを確認する",
    "係数0が回復することを確認する"
  ],
  "引数": {},
  "戻り値": {}
} */
void test_coefficient_adjustment() {
    const std::vector<InterferenceFinding> findings{
        {.specialist = "opening", .delta = -0.1, .destructive = true},
        {.specialist = "endgame", .delta = 0.1, .destructive = false},
        {.specialist = "defensive", .delta = -0.01, .destructive = false},
    };
    const std::vector<double> coefficients{0.5, 0.5, 0.5};
    const std::vector<double> adjusted = kadoka::model_merge::adjust_coefficients(coefficients, findings, 0.5);
    check(near(adjusted[0], 0.25), "destructive coefficient must shrink by (1 - step)");
    check(near(adjusted[1], 0.75), "non-negative coefficient must move toward 1 by step");
    check(near(adjusted[2], 0.5), "drop within tolerance must keep the coefficient");

    const std::vector<InterferenceFinding> recover{{.specialist = "opening", .delta = 0.0, .destructive = false}};
    const std::vector<double> zero{0.0};
    check(near(kadoka::model_merge::adjust_coefficients(zero, recover, 0.5)[0], 0.5),
          "a zero coefficient must recover toward 1");

    expect_invalid_argument([&] { (void)kadoka::model_merge::adjust_coefficients(coefficients, recover, 0.5); },
                            "count mismatch must be rejected");
    expect_invalid_argument([&] { (void)kadoka::model_merge::adjust_coefficients(zero, recover, 0.0); },
                            "zero step must be rejected");
}

/* {
  "責務": { "main": "モデル統合ライブラリの統合、選択、計算量、干渉判定、係数調整を検査する" },
  "処理": [
    "タスクベクトルと平均統合を確認する",
    "不正入力の拒否を確認する",
    "アンサンブルと選択を確認する",
    "forward回数を確認する",
    "破壊的干渉の判定と係数調整を確認する"
  ],
  "引数": {},
  "戻り値": { "exit_code": "0: 成功、1: 検査失敗" }
} */
int main() {
    try {
        test_task_vector();
        test_uniform_merge_is_average();
        test_single_full_coefficient();
        test_merge_rejects_invalid_input();
        test_ensemble_and_selector();
        test_forward_passes();
        test_interference_detection();
        test_coefficient_adjustment();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_model_merge_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_model_merge_test passed\n";
    return 0;
}
