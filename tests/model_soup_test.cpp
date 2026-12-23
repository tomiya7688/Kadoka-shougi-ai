#include "kadoka/soup/model_soup.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::soup::average_weights;
using kadoka::soup::decide_soup_adoption;
using kadoka::soup::SoupAdoptionInput;
using kadoka::soup::SoupAdoptionPolicy;
using kadoka::soup::WeightSet;
using kadoka::soup::WeightTensor;

// 実行したチェック数と失敗数です。終了コードの判定に使います。
int g_checks = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "1つの検証条件を記録し、不成立なら失敗として報告する"
  },
  "引数": {
    "condition": "成立すべき条件",
    "message": "失敗時に表示する説明"
  },
  "副作用": [
    "検査数と失敗数を更新する"
  ]
}
*/
void check(bool condition, const std::string& message) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

/*
{
  "責務": {
    "make_set": "1つの重み配列を持つ checkpoint を作る"
  },
  "引数": {
    "name": "重みの名前",
    "shape": "形状",
    "values": "値"
  },
  "戻り値": [
    "重み1件だけを持つ WeightSet"
  ]
}
*/
WeightSet make_set(const std::string& name, const std::vector<std::size_t>& shape, const std::vector<double>& values) {
    WeightSet set;
    set.tensors[name] = WeightTensor{shape, values};
    return set;
}

/*
{
  "責務": {
    "call_average": "average_weights を呼び、戻り値は例外検査のために捨てる"
  },
  "引数": {
    "checkpoints": "統合する checkpoint の重み"
  },
  "副作用": [
    "なし（例外が出ればそのまま送出する）"
  ]
}
*/
void call_average(const std::vector<WeightSet>& checkpoints) {
    static_cast<void>(average_weights(checkpoints));
}

/*
{
  "責務": {
    "call_decide": "decide_soup_adoption を呼び、戻り値は例外検査のために捨てる"
  },
  "引数": {
    "input": "採用判定の入力"
  },
  "副作用": [
    "なし（例外が出ればそのまま送出する）"
  ]
}
*/
void call_decide(const SoupAdoptionInput& input) {
    static_cast<void>(decide_soup_adoption(input));
}

/*
{
  "責務": {
    "throws_invalid": "関数が std::invalid_argument を投げるかを確かめる"
  },
  "引数": {
    "action": "実行する処理"
  },
  "戻り値": [
    "invalid_argument を投げたら true"
  ]
}
*/
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": {
    "test_uniform_average": "2件と3件の checkpoint の一様平均と形状の保存を確かめる"
  },
  "処理": [
    "1: 2件の平均が要素ごとの中央値になることを確かめる",
    "2: 形状が入力と一致することを確かめる",
    "3: 3件の平均と、入力が変更されないことを確かめる"
  ]
}
*/
void test_uniform_average() {
    const WeightSet a = make_set("w", {2, 2}, {1.0, 2.0, 3.0, 4.0});
    const WeightSet b = make_set("w", {2, 2}, {3.0, 4.0, 5.0, 6.0});
    const WeightSet soup2 = average_weights({a, b});
    check(soup2.tensors.at("w").values == std::vector<double>({2.0, 3.0, 4.0, 5.0}),
          "two-checkpoint uniform average must be element-wise mean");
    check(soup2.tensors.at("w").shape == std::vector<std::size_t>({2, 2}), "soup must keep the input shape");

    const WeightSet c = make_set("w", {2, 2}, {0.0, 0.0, 0.0, 0.0});
    const WeightSet soup3 = average_weights({a, b, c});
    check(soup3.tensors.at("w").values == std::vector<double>({4.0 / 3.0, 2.0, 8.0 / 3.0, 10.0 / 3.0}),
          "three-checkpoint uniform average must divide by checkpoint count");
    check(a.tensors.at("w").values == std::vector<double>({1.0, 2.0, 3.0, 4.0}),
          "input checkpoint must not be modified");
}

/*
{
  "責務": {
    "test_average_rejects_invalid_input": "件数不足・名前・形状・値の不整合を拒否することを確かめる"
  },
  "処理": [
    "1: 空の入力と1件だけの入力を拒否する",
    "2: 重み名の不一致と形状の不一致を拒否する",
    "3: 値の個数の不一致、非有限値、0の次元を拒否する"
  ]
}
*/
void test_average_rejects_invalid_input() {
    const WeightSet a = make_set("w", {2}, {1.0, 2.0});
    check(throws_invalid([] { call_average({}); }), "empty checkpoint list must be rejected");
    check(throws_invalid([&] { call_average({a}); }), "single checkpoint must be rejected");

    const WeightSet other_name = make_set("v", {2}, {1.0, 2.0});
    check(throws_invalid([&] { call_average({a, other_name}); }), "mismatched weight names must be rejected");

    const WeightSet other_shape = make_set("w", {1, 2}, {1.0, 2.0});
    check(throws_invalid([&] { call_average({a, other_shape}); }), "mismatched shapes must be rejected");

    const WeightSet short_values = make_set("w", {2}, {1.0});
    check(throws_invalid([&] { call_average({a, short_values}); }), "value count not matching shape must be rejected");

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const WeightSet nan_values = make_set("w", {2}, {nan, 2.0});
    check(throws_invalid([&] { call_average({a, nan_values}); }), "non-finite values must be rejected");

    const WeightSet zero_dim = make_set("w", {0}, {});
    check(throws_invalid([&] { call_average({a, zero_dim}); }), "zero dimension must be rejected");

    const WeightSet empty_name = make_set("", {2}, {1.0, 2.0});
    check(throws_invalid([&] { call_average({empty_name, empty_name}); }), "empty weight name must be rejected");
}

/*
{
  "責務": {
    "make_input": "検証値と件数から採用判定の入力を作る"
  },
  "引数": {
    "soup": "統合候補の検証値",
    "ingredients": "単独 checkpoint の検証値",
    "samples": "検証件数"
  },
  "戻り値": [
    "既定の採用条件を持つ入力"
  ]
}
*/
SoupAdoptionInput make_input(double soup, std::vector<double> ingredients, std::uint64_t samples) {
    SoupAdoptionInput input;
    input.soup_score = soup;
    input.ingredient_scores = std::move(ingredients);
    input.validation_samples = samples;
    return input;
}

/*
{
  "責務": {
    "test_adoption_requires_no_drop": "既定の許容幅0で、1つでも下回る統合候補を不採用にすることを確かめる"
  },
  "処理": [
    "1: 全ての単独以上の統合候補を採用することを確かめる",
    "2: 単独の1つを下回る統合候補を不採用にし、最小の差を返すことを確かめる",
    "3: 同じ入力に同じ決定を返すことを確かめる"
  ]
}
*/
void test_adoption_requires_no_drop() {
    const auto good = decide_soup_adoption(make_input(0.6, {0.55, 0.58}, 100));
    check(good.adopted, "soup above every ingredient must be adopted");
    check(good.samples_sufficient, "100 samples must satisfy the default minimum");
    check(good.worst_gap > 0.0, "worst gap must be positive when soup beats every ingredient");

    const auto worse = decide_soup_adoption(make_input(0.56, {0.55, 0.6}, 100));
    check(!worse.adopted, "soup below one ingredient must be rejected by default");
    check(worse.worst_gap < 0.0 && worse.worst_gap > -0.05,
          "worst gap must be the largest shortfall against any ingredient");

    const auto again = decide_soup_adoption(make_input(0.56, {0.55, 0.6}, 100));
    check(again.adopted == worse.adopted && again.worst_gap == worse.worst_gap && again.reason == worse.reason,
          "same input must give the same decision");
}

/*
{
  "責務": {
    "test_adoption_with_drop_and_samples": "許容幅と検証件数の下限が判定に効くことを確かめる"
  },
  "処理": [
    "1: 許容幅の内側の低下を採用し、外側の低下を不採用にする",
    "2: 検証件数が下限に届かない時は、差が良くても不採用にする"
  ]
}
*/
void test_adoption_with_drop_and_samples() {
    // 単独 0.6 との差は -0.01 で、許容幅 0.02 の内側。
    SoupAdoptionInput within = make_input(0.59, {0.6, 0.55}, 100);
    within.policy.max_drop = 0.02;
    check(decide_soup_adoption(within).adopted, "drop within max_drop must be adopted");

    SoupAdoptionInput beyond = make_input(0.50, {0.55, 0.6}, 100);
    beyond.policy.max_drop = 0.02;
    check(!decide_soup_adoption(beyond).adopted, "drop beyond max_drop must be rejected");

    SoupAdoptionInput few = make_input(0.9, {0.5, 0.5}, 49);
    const auto insufficient = decide_soup_adoption(few);
    check(!insufficient.adopted && !insufficient.samples_sufficient,
          "samples below the minimum must be rejected even when scores are better");
}

/*
{
  "責務": {
    "test_adoption_rejects_invalid_input": "不正な採用判定の入力を拒否することを確かめる"
  },
  "処理": [
    "1: 単独が1件以下、非有限の検証値を拒否する",
    "2: 負の許容幅、非有限の許容幅、件数の下限0を拒否する"
  ]
}
*/
void test_adoption_rejects_invalid_input() {
    check(throws_invalid([] { call_decide(make_input(0.5, {0.5}, 100)); }), "single ingredient score must be rejected");
    const double nan = std::numeric_limits<double>::quiet_NaN();
    check(throws_invalid([&] { call_decide(make_input(nan, {0.5, 0.5}, 100)); }),
          "non-finite soup score must be rejected");
    check(throws_invalid([&] { call_decide(make_input(0.5, {0.5, nan}, 100)); }),
          "non-finite ingredient score must be rejected");

    SoupAdoptionInput negative = make_input(0.5, {0.5, 0.5}, 100);
    negative.policy.max_drop = -0.1;
    check(throws_invalid([&] { call_decide(negative); }), "negative max_drop must be rejected");

    SoupAdoptionInput zero_samples = make_input(0.5, {0.5, 0.5}, 100);
    zero_samples.policy.min_validation_samples = 0;
    check(throws_invalid([&] { call_decide(zero_samples); }), "zero minimum samples must be rejected");
}

} // namespace

int main() {
    test_uniform_average();
    test_average_rejects_invalid_input();
    test_adoption_requires_no_drop();
    test_adoption_with_drop_and_samples();
    test_adoption_rejects_invalid_input();

    std::cout << "model_soup_test: checks=" << g_checks << " failures=" << g_failures << '\n';
    return g_failures == 0 ? 0 : 1;
}
