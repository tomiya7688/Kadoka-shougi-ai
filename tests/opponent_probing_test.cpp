#include "kadoka/opponent_probing/probe_selection.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::opponent_probing::blended_score;
using kadoka::opponent_probing::default_max_probes;
using kadoka::opponent_probing::default_max_strength_loss;
using kadoka::opponent_probing::default_probe_budget;
using kadoka::opponent_probing::default_probe_weight;
using kadoka::opponent_probing::pareto_front;
using kadoka::opponent_probing::ProbeBudget;
using kadoka::opponent_probing::ProbeCandidate;
using kadoka::opponent_probing::select_weighted;
using kadoka::opponent_probing::select_within_budget;
using kadoka::opponent_probing::SelectionResult;
using kadoka::opponent_probing::validate_budget;
using kadoka::opponent_probing::validate_candidates;
using kadoka::opponent_probing::validate_weight;

/*
{
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "処理": ["条件が偽なら runtime_error を送出する"],
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "near": "2 つの浮動小数が許容誤差内で等しいかを判定する" },
  "処理": ["差の絶対値が 1e-12 以下なら等しいとみなす"],
  "引数": { "a": "比較する値", "b": "比較する値" },
  "戻り値": { "equal": "許容誤差内で等しければ true" },
  "副作用": { "状態": "なし" },
  "エラー": {}
}
*/
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-12;
}

/*
{
  "責務": { "expect_throw": "関数が std::invalid_argument を送出することを確かめる" },
  "処理": ["関数を呼び、invalid_argument が出れば成功とする", "出なければ失敗として例外を送出する"],
  "引数": { "action": "呼び出す処理", "message": "失敗理由" },
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "invalid_argument が送出されなかった" }
}
*/
void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "test_weight_range": "重みの範囲の検査（境界値は許し、範囲外・NaN・無限大は拒否する）を確かめる" },
  "処理": ["0 と 1 と中間値を受理する", "負値・1 超過・NaN・正負の無限大を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_weight_range() {
    validate_weight(0.0);
    validate_weight(0.5);
    validate_weight(1.0);
    expect_throw([] { validate_weight(-0.000001); }, "negative weight must be rejected");
    expect_throw([] { validate_weight(1.000001); }, "weight above 1 must be rejected");
    expect_throw([] { validate_weight(std::numeric_limits<double>::quiet_NaN()); }, "NaN weight must be rejected");
    expect_throw([] { validate_weight(std::numeric_limits<double>::infinity()); }, "infinite weight must be rejected");
    expect_throw([] { validate_weight(-std::numeric_limits<double>::infinity()); },
                 "negative infinite weight must be rejected");
}

/*
{
  "責務": { "test_candidate_validation": "候補の空と値の範囲（有限・[0,1]）の検査を確かめる" },
  "処理": ["空の候補列を拒否する", "強さと情報価値の範囲外・NaN を拒否する", "範囲内の境界値は受理する"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_candidate_validation() {
    const std::vector<ProbeCandidate> empty{};
    expect_throw([&] { validate_candidates(empty); }, "empty candidates must be rejected");

    const std::vector<ProbeCandidate> ok{{0.0, 0.0}, {1.0, 1.0}};
    validate_candidates(ok);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<ProbeCandidate> strength_over{{1.2, 0.1}};
    const std::vector<ProbeCandidate> strength_nan{{nan, 0.1}};
    const std::vector<ProbeCandidate> information_negative{{0.5, -0.1}};
    const std::vector<ProbeCandidate> information_inf{{0.5, std::numeric_limits<double>::infinity()}};
    expect_throw([&] { validate_candidates(strength_over); }, "strength above 1 must be rejected");
    expect_throw([&] { validate_candidates(strength_nan); }, "NaN strength must be rejected");
    expect_throw([&] { validate_candidates(information_negative); }, "negative information must be rejected");
    expect_throw([&] { validate_candidates(information_inf); }, "infinite information must be rejected");
}

/*
{
  "責務": { "test_blend_endpoints": "重み 0 は強さ、重み 1 は情報価値と一致することを確かめる" },
  "処理": ["重み 0 の混合スコアが強さと一致することを見る", "重み 1 の混合スコアが情報価値と一致することを見る", "重み 0.25 では按分になることを見る"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_blend_endpoints() {
    const ProbeCandidate c{0.8, 0.3};
    require(blended_score(c, 0.0) == c.strength, "weight 0 must equal strength exactly");
    require(blended_score(c, 1.0) == c.information, "weight 1 must equal information exactly");
    require(near(blended_score(c, 0.25), 0.75 * 0.8 + 0.25 * 0.3), "weight 0.25 must blend linearly");
}

/*
{
  "責務": { "test_weight_zero_prefers_strength": "重み 0 では強さが最大の候補を選び、情報価値の高さを見ないことを確かめる" },
  "処理": ["強い手と情報の多い手を並べる", "重み 0 で強い手の添字を得る"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_weight_zero_prefers_strength() {
    // 添字 0 は強い手、添字 1 は情報の多い手
    const std::vector<ProbeCandidate> candidates{{0.9, 0.1}, {0.4, 1.0}};
    const SelectionResult result = select_weighted(candidates, 0.0);
    require(result.index == 0, "weight 0 must pick the strongest candidate");
    require(near(result.score, 0.9), "weight 0 score must be the strength");
}

/*
{
  "責務": { "test_weight_one_prefers_information": "重み 1 では情報価値が最大の候補を選ぶことを確かめる" },
  "処理": ["強い手と情報の多い手を並べる", "重み 1 で情報の多い手の添字を得る"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_weight_one_prefers_information() {
    const std::vector<ProbeCandidate> candidates{{0.9, 0.1}, {0.4, 1.0}};
    const SelectionResult result = select_weighted(candidates, 1.0);
    require(result.index == 1, "weight 1 must pick the most informative candidate");
    require(near(result.score, 1.0), "weight 1 score must be the information");
}

/*
{
  "責務": { "test_weight_switches_choice": "中間の重みで、強さと情報価値のどちらを重視するかで選択が切り替わることを確かめる" },
  "処理": ["重みを 0 から 1 まで動かし、選ばれる添字が一度だけ切り替わることを見る"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_weight_switches_choice() {
    // 添字 0: 強さ 0.9・情報 0.1 、添字 1: 強さ 0.4・情報 1.0。交差は 0.9 - 0.8w = 0.4 + 0.6w より w = 0.5 付近
    const std::vector<ProbeCandidate> candidates{{0.9, 0.1}, {0.4, 1.0}};
    require(select_weighted(candidates, 0.3).index == 0, "weight 0.3 must still prefer strength");
    require(select_weighted(candidates, 0.7).index == 1, "weight 0.7 must prefer information");
}

/*
{
  "責務": { "test_tie_breaks": "同点の決め方（強さが大きい方、それも同じなら先頭）を確かめる" },
  "処理": ["混合スコアが同じで強さが違う候補では強い方を選ぶ", "混合スコアも強さも同じなら先頭を選ぶ"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_tie_breaks() {
    // 重み 0.5 で両方の混合スコアが 0.5 になる組。強さが大きい方（添字 1）を選ぶ
    const std::vector<ProbeCandidate> stronger_later{{0.4, 0.6}, {0.6, 0.4}};
    const SelectionResult tie_strength = select_weighted(stronger_later, 0.5);
    require(tie_strength.index == 1, "tie must prefer the candidate with higher strength");

    // 強さも情報も同じ候補は、先頭（添字 0）を選ぶ
    const std::vector<ProbeCandidate> identical{{0.5, 0.5}, {0.5, 0.5}, {0.5, 0.5}};
    require(select_weighted(identical, 0.5).index == 0, "full tie must prefer the first candidate");
}

/*
{
  "責務": { "test_invalid_inputs": "不正な重み・空の候補を選択が拒否することを確かめる" },
  "処理": ["範囲外の重みを拒否する", "空の候補を拒否する", "範囲外の候補値を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_invalid_inputs() {
    const std::vector<ProbeCandidate> candidates{{0.5, 0.5}};
    expect_throw([&] { [[maybe_unused]] const auto unused = select_weighted(candidates, 1.5); },
                 "select must reject weight above 1");
    expect_throw([&] { [[maybe_unused]] const auto unused = select_weighted(candidates, -0.5); },
                 "select must reject negative weight");
    expect_throw([&] { [[maybe_unused]] const auto unused = select_weighted(std::vector<ProbeCandidate>{}, 0.5); },
                 "select must reject empty candidates");
    expect_throw(
        [&] { [[maybe_unused]] const auto unused = select_weighted(std::vector<ProbeCandidate>{{2.0, 0.0}}, 0.5); },
        "select must reject strength out of range");
}

/*
{
  "責務": { "test_deterministic": "同じ入力なら同じ結果が返ることを確かめる" },
  "処理": ["同じ入力で 2 回選び、添字と混合スコアが一致することを見る"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_deterministic() {
    const std::vector<ProbeCandidate> candidates{{0.2, 0.9}, {0.7, 0.3}, {0.55, 0.55}};
    const SelectionResult first = select_weighted(candidates, 0.42);
    const SelectionResult second = select_weighted(candidates, 0.42);
    require(first.index == second.index, "same input must give the same index");
    require(first.score == second.score, "same input must give the same score");
}

/*
{
  "責務": { "test_budget_validation": "探りの予算の検査（強さの低下幅は [0,1] の有限値のみ、回数は任意）を確かめる" },
  "処理": ["低下幅 0 と 1 と中間値を受理する", "負値・1 超過・NaN・無限大を拒否する", "回数 0 を受理する"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_budget_validation() {
    validate_budget(ProbeBudget{0, 0.0});
    validate_budget(ProbeBudget{3, 1.0});
    validate_budget(ProbeBudget{5, 0.25});
    expect_throw([] { validate_budget(ProbeBudget{1, -0.1}); }, "budget must reject negative loss");
    expect_throw([] { validate_budget(ProbeBudget{1, 1.1}); }, "budget must reject loss above 1");
    expect_throw([] { validate_budget(ProbeBudget{1, std::numeric_limits<double>::quiet_NaN()}); },
                 "budget must reject NaN loss");
    expect_throw([] { validate_budget(ProbeBudget{1, std::numeric_limits<double>::infinity()}); },
                 "budget must reject infinite loss");
}

/*
{
  "責務": { "test_budget_zero_never_probes": "探りの回数の上限が 0 なら、重みが 1 でも最強の候補を選ぶことを確かめる" },
  "処理": ["重み 1 で情報価値だけなら選ばれる候補を、上限 0 では最強の候補に戻すことを見る"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_budget_zero_never_probes() {
    const std::vector<ProbeCandidate> candidates{{0.9, 0.1}, {0.6, 0.95}};
    const SelectionResult probe = select_weighted(candidates, 1.0);
    require(probe.index == 1, "precondition: weight 1 must choose the informative candidate");
    const SelectionResult chosen = select_within_budget(candidates, 1.0, ProbeBudget{0, 1.0}, 0);
    require(chosen.index == 0, "zero probe budget must choose the strongest candidate");
    require(near(chosen.score, blended_score(candidates[0], 1.0)), "score must follow the weight");
}

/*
{
  "責務": { "test_budget_probe_count": "探りの回数が上限に達すると、探らずに最強の候補を選ぶことを確かめる" },
  "処理": ["回数が上限未満なら重みどおりに選ぶ", "回数が上限に達したら最強の候補を選ぶ"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_budget_probe_count() {
    const std::vector<ProbeCandidate> candidates{{0.9, 0.1}, {0.6, 0.95}};
    const ProbeBudget budget{2, 1.0};
    require(select_within_budget(candidates, 1.0, budget, 1).index == 1, "one probe used must still allow probing");
    require(select_within_budget(candidates, 1.0, budget, 2).index == 0, "probe limit reached must choose strongest");
    require(select_within_budget(candidates, 1.0, budget, 9).index == 0, "exceeding the limit must choose strongest");
}

/*
{
  "責務": { "test_budget_strength_loss": "強さの低下幅の上限を超える探りを拒否し、境界は許すことを確かめる" },
  "処理": [
    "低下幅が上限を超える候補は選ばれず、最強の候補に戻る",
    "低下幅が上限と等しい候補は許される",
    "最強の候補自身は低下幅 0 で常に許される"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_budget_strength_loss() {
    // 最強は 0.75。候補 1 は強さ 0.5 で低下幅 0.25、候補 2 は強さ 0.25 で低下幅 0.5
    const std::vector<ProbeCandidate> candidates{{0.75, 0.0}, {0.5, 1.0}, {0.25, 1.0}};
    require(select_within_budget(candidates, 1.0, ProbeBudget{5, 0.25}, 0).index == 1,
            "loss equal to the limit must be allowed");
    require(select_within_budget(candidates, 1.0, ProbeBudget{5, 0.2}, 0).index == 0,
            "loss above the limit must fall back to strongest");
    require(select_within_budget(candidates, 1.0, ProbeBudget{5, 0.0}, 0).index == 0,
            "zero loss limit must choose strongest");
}

/*
{
  "責務": { "test_budget_rejects_bad_inputs": "探りの予算付き選択が不正な重み・候補・予算を拒否することを確かめる" },
  "処理": ["重みの範囲外、候補の空、候補の値の範囲外、予算の範囲外をそれぞれ拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果" }
}
*/
void test_budget_rejects_bad_inputs() {
    const std::vector<ProbeCandidate> candidates{{0.5, 0.5}};
    expect_throw(
        [&] { [[maybe_unused]] const auto unused = select_within_budget(candidates, 1.5, ProbeBudget{1, 0.5}, 0); },
        "budget select must reject weight above 1");
    expect_throw(
        [&] {
            [[maybe_unused]] const auto unused =
                select_within_budget(std::vector<ProbeCandidate>{}, 0.5, ProbeBudget{1, 0.5}, 0);
        },
        "budget select must reject empty candidates");
    expect_throw(
        [&] { [[maybe_unused]] const auto unused = select_within_budget(candidates, 0.5, ProbeBudget{1, 2.0}, 0); },
        "budget select must reject loss out of range");
}

} // namespace

/*
{
  "責務": { "test_defaults": "既定値の定数と既定の予算が検査を通り、既定の重みが範囲内であることを確かめる" },
  "処理": ["既定の重みを validate_weight で検査する", "既定の予算を作り、validate_budget で検査し、値が定数と一致することを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "既定値が検査を通らない、または定数と一致しない" }
}
*/
void test_defaults() {
    validate_weight(default_probe_weight);
    const ProbeBudget budget = default_probe_budget();
    validate_budget(budget);
    require(budget.max_probes == default_max_probes, "default budget max_probes mismatch");
    require(budget.max_strength_loss == default_max_strength_loss, "default budget max_strength_loss mismatch");
}

/*
{
  "責務": { "test_pareto_front": "非劣な候補の添字が正しく残り、完全に同じ候補はどちらも残り、空と範囲外を拒否することを確かめる" },
  "処理": [
    "強さと情報価値が互いにトレードオフの候補を与え、劣る候補だけが除かれることを確かめる",
    "同一の候補は両方残ることを確かめる",
    "空の列と範囲外の値を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる結果、または拒否されるべき入力が通った" }
}
*/
void test_pareto_front() {
    const std::vector<ProbeCandidate> candidates{{0.9, 0.1}, {0.5, 0.5}, {0.1, 0.9}, {0.4, 0.4}, {0.5, 0.5}};
    const std::vector<std::size_t> expected{0, 1, 2, 4};
    require(pareto_front(candidates) == expected, "pareto front should drop only the dominated candidate");

    const std::vector<ProbeCandidate> single{{0.3, 0.3}};
    require(pareto_front(single) == std::vector<std::size_t>{0}, "single candidate must remain");

    expect_throw([] { (void)pareto_front(std::vector<ProbeCandidate>{}); }, "empty candidates must be rejected");
    expect_throw([] { (void)pareto_front(std::vector<ProbeCandidate>{{1.5, 0.0}}); }, "out of range must be rejected");
}

/*
{
  "責務": { "main": "重み付き探り手選択の純粋部分の試験を実行し、失敗があれば終了コードを非0にする" },
  "処理": ["各試験を順に実行する", "例外が出た試験の理由を標準エラーへ書く"],
  "引数": {},
  "戻り値": { "exit_code": "全試験が成功なら 0、失敗があれば 1" },
  "副作用": { "状態": "標準出力と標準エラーへ結果を書く" },
  "エラー": {}
}
*/
int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"test_weight_range", test_weight_range},
        {"test_candidate_validation", test_candidate_validation},
        {"test_blend_endpoints", test_blend_endpoints},
        {"test_weight_zero_prefers_strength", test_weight_zero_prefers_strength},
        {"test_weight_one_prefers_information", test_weight_one_prefers_information},
        {"test_weight_switches_choice", test_weight_switches_choice},
        {"test_tie_breaks", test_tie_breaks},
        {"test_invalid_inputs", test_invalid_inputs},
        {"test_deterministic", test_deterministic},
        {"test_budget_validation", test_budget_validation},
        {"test_budget_zero_never_probes", test_budget_zero_never_probes},
        {"test_budget_probe_count", test_budget_probe_count},
        {"test_budget_strength_loss", test_budget_strength_loss},
        {"test_budget_rejects_bad_inputs", test_budget_rejects_bad_inputs},
        {"test_defaults", test_defaults},
        {"test_pareto_front", test_pareto_front},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
