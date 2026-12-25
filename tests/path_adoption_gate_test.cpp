#include "kadoka/trainer_v1/path_adoption_gate.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

using kadoka::trainer_v1::AdoptionVerdict;
using kadoka::trainer_v1::judge_path_adoption;
using kadoka::trainer_v1::PathAdoptionInput;
using kadoka::trainer_v1::PathAdoptionThresholds;

namespace {

// 失敗した検査の件数。CHECK が加算し、main の戻り値に使う。
int g_failures = 0;

// {
//   責務: [check: 条件を1件検査し、失敗なら説明を表示して件数を増やす],
//   引数: [ok: 検査する条件の結果] [what: 検査内容の説明],
//   戻り値: []
// }
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

// {
//   責務: [good_input: 全条件を満たす学習型の測定値を作る],
//   引数: [],
//   戻り値: [PathAdoptionInput: 採用になる入力]
// }
PathAdoptionInput good_input() {
    PathAdoptionInput input;
    input.learning_model = true;
    input.strength_gain = 5.0;
    input.path_contribution_gain = 0.02;
    input.constraints_satisfied = true;
    input.sample_count = 5000;
    return input;
}

// {
//   責務: [test_adopt_when_both_pass: 経路寄与と棋力が閾値を満たせば採用になることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_adopt_when_both_pass() {
    const auto result = judge_path_adoption(good_input());
    check(result.verdict == AdoptionVerdict::adopt, "経路寄与と棋力が満たされれば adopt になる");

    PathAdoptionInput no_strength_loss = good_input();
    no_strength_loss.strength_gain = 0.0; // 棋力差は閾値 0.0 以上なので採用
    check(judge_path_adoption(no_strength_loss).verdict == AdoptionVerdict::adopt,
          "棋力差が閾値ちょうど（0.0）なら adopt になる");
}

// {
//   責務: [test_reject_when_path_gain_not_positive: 経路寄与が閾値以下なら不採用になることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_reject_when_path_gain_not_positive() {
    PathAdoptionInput input = good_input();
    input.path_contribution_gain = 0.0; // 閾値 0.0 は「超える」必要があるため不採用
    check(judge_path_adoption(input).verdict == AdoptionVerdict::reject, "経路寄与が閾値ちょうどなら reject になる");

    input = good_input();
    input.path_contribution_gain = -0.01;
    check(judge_path_adoption(input).verdict == AdoptionVerdict::reject,
          "経路寄与が負なら reject になる（経路を使うと悪化する）");
}

// {
//   責務: [test_reject_when_strength_regresses: 棋力が閾値未満なら不採用になることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_reject_when_strength_regresses() {
    PathAdoptionInput input = good_input();
    input.strength_gain = -1.0;
    check(judge_path_adoption(input).verdict == AdoptionVerdict::reject, "棋力が下がれば reject になる");
}

// {
//   責務: [test_reject_when_constraints_broken: 既存制約違反は他の測定値に関係なく不採用になることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_reject_when_constraints_broken() {
    PathAdoptionInput input = good_input();
    input.constraints_satisfied = false;
    check(judge_path_adoption(input).verdict == AdoptionVerdict::reject, "既存制約違反は reject になる");
}

// {
//   責務: [test_not_applicable_for_non_learning: 非学習型は判定対象外になることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_not_applicable_for_non_learning() {
    PathAdoptionInput input = good_input();
    input.learning_model = false;
    input.path_contribution_gain = std::nullopt;
    input.strength_gain = std::nullopt;
    check(judge_path_adoption(input).verdict == AdoptionVerdict::not_applicable,
          "非学習型は not_applicable になり、測定値が無くても学習を強制しない");
}

// {
//   責務: [test_undecided_when_samples_short: sample件数が最小件数に届かないときは判断を保留することを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_undecided_when_samples_short() {
    PathAdoptionInput input = good_input();
    input.sample_count = 999; // 既定の最小件数 1000 に届かない
    check(judge_path_adoption(input).verdict == AdoptionVerdict::undecided,
          "sample件数が最小件数未満なら undecided になる");

    input.sample_count = 1000; // ちょうど最小件数なら判定する
    check(judge_path_adoption(input).verdict == AdoptionVerdict::adopt, "sample件数が最小件数ちょうどなら判定される");
}

// {
//   責務: [test_undecided_when_unmeasured: 経路寄与または棋力が未測定のとき判断を保留することを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_undecided_when_unmeasured() {
    PathAdoptionInput input = good_input();
    input.strength_gain = std::nullopt;
    check(judge_path_adoption(input).verdict == AdoptionVerdict::undecided, "棋力が未測定なら undecided になる");

    input = good_input();
    input.path_contribution_gain = std::nullopt;
    check(judge_path_adoption(input).verdict == AdoptionVerdict::undecided, "経路寄与が未測定なら undecided になる");
}

// {
//   責務: [test_custom_thresholds: 呼び出し側の閾値が判定に使われることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_custom_thresholds() {
    PathAdoptionThresholds strict;
    strict.min_path_contribution_gain = 0.05;
    check(judge_path_adoption(good_input(), strict).verdict == AdoptionVerdict::reject,
          "閾値を上げると、同じ測定値は reject になる");

    PathAdoptionThresholds lenient;
    lenient.min_sample_count = 10;
    PathAdoptionInput small = good_input();
    small.sample_count = 10;
    check(judge_path_adoption(small, lenient).verdict == AdoptionVerdict::adopt,
          "最小件数を下げると、少ない sample でも判定される");
}

// {
//   責務: [test_rejects_non_finite: NaN と無限大の測定値・閾値を例外にすることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_rejects_non_finite() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    PathAdoptionInput input = good_input();
    input.path_contribution_gain = nan;
    bool threw = false;
    try {
        judge_path_adoption(input);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "経路寄与が NaN なら invalid_argument になる");

    input = good_input();
    input.strength_gain = inf;
    threw = false;
    try {
        judge_path_adoption(input);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "棋力差が無限大なら invalid_argument になる");

    PathAdoptionThresholds bad;
    bad.min_strength_gain = nan;
    threw = false;
    try {
        judge_path_adoption(good_input(), bad);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "閾値が NaN なら invalid_argument になる");
}

} // namespace

int main() {
    test_adopt_when_both_pass();
    test_reject_when_path_gain_not_positive();
    test_reject_when_strength_regresses();
    test_reject_when_constraints_broken();
    test_not_applicable_for_non_learning();
    test_undecided_when_samples_short();
    test_undecided_when_unmeasured();
    test_custom_thresholds();
    test_rejects_non_finite();

    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "path_adoption_gate_test: all checks passed\n";
    return 0;
}
