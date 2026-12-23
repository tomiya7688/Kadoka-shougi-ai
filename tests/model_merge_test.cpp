#include "kadoka/merge/task_arithmetic.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::merge::CoefficientLimits;
using kadoka::merge::Tensor;
using kadoka::merge::WeightSet;

/*
{
  "責務": { "expect": "失敗した契約検証を位置と共にテスト失敗へ変換する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗理由"
  },
  "戻り値": { "なし": "条件が成立すれば何もしない" },
  "エラー": { "std::runtime_error": "条件が偽の時" },
  "副作用": ["なし"]
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_throws": "関数が std::invalid_argument を送出することを確かめる" },
  "処理": ["関数を実行し、invalid_argument が出れば成功とする", "例外が出ない、または別の型なら失敗とする"],
  "引数": {
    "action": "実行する処理",
    "message": "失敗理由"
  },
  "戻り値": { "なし": "期待どおりの例外なら何もしない" },
  "エラー": { "std::runtime_error": "例外が出ない、または別の例外型の時" },
  "副作用": ["なし"]
}
*/
template <typename Action> void expect_throws(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "make_weights": "テスト用の単一テンソルの WeightSet を作る" },
  "引数": {
    "name": "テンソル名",
    "values": "平坦化した要素値"
  },
  "戻り値": { "weights": "形状が [要素数] の1テンソルだけを持つ重み" },
  "副作用": ["なし"]
}
*/
WeightSet make_weights(const std::string& name, const std::vector<float>& values) {
    return WeightSet{Tensor{name, {values.size()}, values}};
}

/*
{
  "責務": { "near": "2つの浮動小数点数がテスト用の許容誤差内で一致するかを調べる" },
  "引数": {
    "lhs": "比較する一方",
    "rhs": "比較するもう一方"
  },
  "戻り値": { "equal": "誤差 1e-6 以内なら true" },
  "副作用": ["なし"]
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-6;
}

/*
{
  "責務": { "test_task_vector_is_difference": "微調整後と基礎の差がタスクベクトルになることを検証する" },
  "処理": ["差の値と構造（名前・形状）が base と同じことを確かめる"],
  "副作用": ["なし"]
}
*/
void test_task_vector_is_difference() {
    const WeightSet base = make_weights("w", {1.0f, 2.0f, -3.0f});
    const WeightSet finetuned = make_weights("w", {1.5f, 1.0f, -3.0f});
    const WeightSet tau = kadoka::merge::make_task_vector(finetuned, base);
    expect(tau.size() == 1, "タスクベクトルのテンソル数が一致しません");
    expect(tau[0].name == "w" && tau[0].shape == base[0].shape, "タスクベクトルの構造が base と一致しません");
    expect(near(tau[0].values[0], 0.5) && near(tau[0].values[1], -1.0) && near(tau[0].values[2], 0.0),
           "タスクベクトルの差が正しくありません");
}

/*
{
  "責務": { "test_identical_models_give_zero_vector": "同じ重みから作ったタスクベクトルが0になることを検証する" },
  "処理": ["全要素が0になることを確かめる", "係数を変えても統合結果が base と同じになることを確かめる"],
  "副作用": ["なし"]
}
*/
void test_identical_models_give_zero_vector() {
    const WeightSet base = make_weights("w", {0.25f, -0.5f});
    const WeightSet tau = kadoka::merge::make_task_vector(base, base);
    expect(near(tau[0].values[0], 0.0) && near(tau[0].values[1], 0.0), "同一重みのタスクベクトルが0ではありません");
    const WeightSet merged = kadoka::merge::merge_task_vectors(base, {tau}, {0.7});
    expect(near(merged[0].values[0], 0.25) && near(merged[0].values[1], -0.5),
           "零のタスクベクトルの統合結果が base と一致しません");
}

/*
{
  "責務": { "test_merge_is_base_plus_scaled_sum": "統合が base + Σ c_i τ_i になることを検証する" },
  "処理": ["2つのタスクベクトルを正と負の係数で加算し、期待値と比べる", "入力の重みが変更されていないことを確かめる"],
  "副作用": ["なし"]
}
*/
void test_merge_is_base_plus_scaled_sum() {
    const WeightSet base = make_weights("w", {1.0f, 1.0f});
    const WeightSet a = make_weights("w", {1.0f, 0.0f});
    const WeightSet b = make_weights("w", {0.0f, 2.0f});
    const WeightSet ta = kadoka::merge::make_task_vector(a, base);
    const WeightSet tb = kadoka::merge::make_task_vector(b, base);
    const WeightSet merged = kadoka::merge::merge_task_vectors(base, {ta, tb}, {0.5, -0.25});
    // 期待値: base + 0.5 * (0, -1) + (-0.25) * (-1, 1)
    expect(near(merged[0].values[0], 1.25) && near(merged[0].values[1], 0.25),
           "統合結果が base + Σ c_i τ_i と一致しません");
    expect(near(base[0].values[0], 1.0) && near(base[0].values[1], 1.0), "入力の base が変更されました");
}

/*
{
  "責務": { "test_zero_coefficients_return_base": "係数がすべて0なら base と同じ重みを返すことを検証する" },
  "副作用": ["なし"]
}
*/
void test_zero_coefficients_return_base() {
    const WeightSet base = make_weights("w", {3.0f, -2.0f});
    const WeightSet tau = kadoka::merge::make_task_vector(make_weights("w", {5.0f, 5.0f}), base);
    const WeightSet merged = kadoka::merge::merge_task_vectors(base, {tau}, {0.0});
    expect(near(merged[0].values[0], 3.0) && near(merged[0].values[1], -2.0), "係数0の統合結果が base と一致しません");
}

/*
{
  "責務": { "test_coefficient_count_must_match": "係数の個数がタスクベクトルの個数と一致しない時に拒否することを検証する" },
  "副作用": ["なし"]
}
*/
void test_coefficient_count_must_match() {
    const WeightSet base = make_weights("w", {0.0f});
    const WeightSet tau = make_weights("w", {1.0f});
    expect_throws([&] { kadoka::merge::merge_task_vectors(base, {tau}, {}); }, "係数が不足しているのに拒否されません");
    expect_throws([&] { kadoka::merge::merge_task_vectors(base, {tau}, {0.1, 0.2}); },
                  "係数が余分なのに拒否されません");
}

/*
{
  "責務": { "test_coefficient_range_and_finiteness": "範囲外・NaN・無限大の係数を拒否し、両端は受理することを検証する" },
  "副作用": ["なし"]
}
*/
void test_coefficient_range_and_finiteness() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    expect_throws([&] { kadoka::merge::validate_coefficients({1.5}, 1); }, "上限を超える係数が拒否されません");
    expect_throws([&] { kadoka::merge::validate_coefficients({-1.01}, 1); }, "下限未満の係数が拒否されません");
    expect_throws([&] { kadoka::merge::validate_coefficients({nan}, 1); }, "NaN の係数が拒否されません");
    expect_throws([&] { kadoka::merge::validate_coefficients({inf}, 1); }, "無限大の係数が拒否されません");
    // 両端を含むことを確かめる
    kadoka::merge::validate_coefficients({-1.0, 1.0}, 2);
    // 利用者が範囲を変えた時も検査する
    expect_throws([&] { kadoka::merge::validate_coefficients({1.5}, 1, CoefficientLimits{0.0, 1.0}); },
                  "指定した範囲の外の係数が拒否されません");
    expect_throws([&] { kadoka::merge::validate_coefficients({0.5}, 1, CoefficientLimits{1.0, 0.0}); },
                  "下限が上限より大きい範囲が拒否されません");
}

/*
{
  "責務": { "test_structure_mismatch_rejected": "テンソル名・形状・要素数・テンソル数の不一致を拒否することを検証する" },
  "副作用": ["なし"]
}
*/
void test_structure_mismatch_rejected() {
    const WeightSet base = make_weights("w", {0.0f, 0.0f});
    expect_throws([&] { kadoka::merge::make_task_vector(make_weights("v", {0.0f, 0.0f}), base); },
                  "テンソル名の不一致が拒否されません");
    expect_throws([&] { kadoka::merge::make_task_vector(make_weights("w", {0.0f}), base); },
                  "形状の不一致が拒否されません");
    expect_throws([&] { kadoka::merge::make_task_vector(WeightSet{}, base); }, "テンソル数の不一致が拒否されません");
    expect_throws([&] { kadoka::merge::merge_task_vectors(base, {make_weights("v", {0.0f, 0.0f})}, {0.1}); },
                  "統合時のタスクベクトルの構造の不一致が拒否されません");
}

/*
{
  "責務": { "test_weight_set_integrity": "テンソル名の重複・空と、要素数と形状の不一致を拒否することを検証する" },
  "副作用": ["なし"]
}
*/
void test_weight_set_integrity() {
    expect_throws(
        [] { kadoka::merge::validate_weight_set(WeightSet{Tensor{"w", {1}, {0.0f}}, Tensor{"w", {1}, {0.0f}}}); },
        "テンソル名の重複が拒否されません");
    expect_throws([] { kadoka::merge::validate_weight_set(WeightSet{Tensor{"", {1}, {0.0f}}}); },
                  "空のテンソル名が拒否されません");
    expect_throws([] { kadoka::merge::validate_weight_set(WeightSet{Tensor{"w", {2, 2}, {0.0f}}}); },
                  "要素数と形状の不一致が拒否されません");
}

} // namespace

int main() {
    try {
        test_task_vector_is_difference();
        test_identical_models_give_zero_vector();
        test_merge_is_base_plus_scaled_sum();
        test_zero_coefficients_return_base();
        test_coefficient_count_must_match();
        test_coefficient_range_and_finiteness();
        test_structure_mismatch_rejected();
        test_weight_set_integrity();
    } catch (const std::exception& error) {
        std::cerr << "model_merge_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "model_merge_test passed\n";
    return 0;
}
