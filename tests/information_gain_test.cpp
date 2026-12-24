#include "kadoka/opponent_probing/information_gain.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::opponent_probing::information_value;
using kadoka::opponent_probing::ReactionModel;
using kadoka::opponent_probing::validate_reaction_model;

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
  "戻り値": { "equal": "許容誤差内なら true" },
  "副作用": { "状態": "なし" },
  "エラー": {}
}
*/
bool near(double a, double b) {
    // 試験の比較は 1e-12 の許容誤差で行う（試験内部の値で、仕様ではない）
    return std::fabs(a - b) <= 1e-12;
}

/*
{
  "責務": { "expect_invalid": "関数が std::invalid_argument を送出することを確かめる" },
  "処理": ["関数を実行し、invalid_argument が出なければ失敗とする"],
  "引数": { "action": "実行する処理" },
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "invalid_argument が送出されなかった" }
}
*/
void expect_invalid(const std::function<void()>& action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected std::invalid_argument");
}

/*
{
  "責務": { "test_uninformative_reaction": "反応が型によらず同じ分布のとき情報価値が 0 になることを検証する" },
  "処理": ["全型で同じ反応分布の尤度を与え、情報価値が 0 になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_uninformative_reaction() {
    ReactionModel model{{0.5, 0.5}, {{0.3, 0.3}, {0.7, 0.7}}};
    require(near(information_value(model), 0.0), "identical reactions must give zero information");
}

/*
{
  "責務": { "test_fully_revealing_reaction": "反応が型を完全に示すとき、一様な事前分布で情報価値が 1 になることを検証する" },
  "処理": ["型ごとに異なる反応だけが起きる尤度を与え、情報価値が 1 になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_fully_revealing_reaction() {
    ReactionModel two{{0.5, 0.5}, {{1.0, 0.0}, {0.0, 1.0}}};
    require(near(information_value(two), 1.0), "fully revealing two-type model must give 1");
    ReactionModel three{{1.0 / 3, 1.0 / 3, 1.0 / 3}, {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
    require(near(information_value(three), 1.0), "fully revealing three-type model must give 1");
}

/*
{
  "責務": { "test_certain_prior": "型が事前に確定しているとき情報価値が 0 になることを検証する" },
  "処理": ["事前確率が 1 の型を含むモデルで、反応が違っても情報価値が 0 になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_certain_prior() {
    ReactionModel model{{1.0, 0.0}, {{1.0, 0.0}, {0.0, 1.0}}};
    require(near(information_value(model), 0.0), "certain prior must give zero information");
}

/*
{
  "責務": { "test_single_type": "型が 1 つだけのとき情報価値が 0 になることを検証する" },
  "処理": ["型が 1 つのモデルを与え、情報価値が 0 になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_single_type() {
    ReactionModel model{{1.0}, {{1.0}}};
    require(near(information_value(model), 0.0), "single type must give zero information");
}

/*
{
  "責務": { "test_binary_channel_value": "二値の対称な通信路の情報量が既知の解析値と一致することを検証する" },
  "処理": [
    "事前 0.5、正答率 0.9 の対称な反応を与える",
    "相互情報量 ln2 - H(0.9) を ln2 で割った値と比べる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_binary_channel_value() {
    const double p = 0.9;
    ReactionModel model{{0.5, 0.5}, {{p, 1.0 - p}, {1.0 - p, p}}};
    const double h = -(p * std::log(p) + (1.0 - p) * std::log(1.0 - p));
    const double expected = (std::log(2.0) - h) / std::log(2.0);
    require(near(information_value(model), expected), "binary channel information must match analytic value");
}

/*
{
  "責務": { "test_bounds_and_monotonic_in_noise": "情報価値が [0,1] に入り、ノイズが増えると減ることを検証する" },
  "処理": [
    "正答率を 1 から 0.5 へ下げていき、各値が [0,1] に入ることを確かめる",
    "正答率が下がるほど情報価値が下がることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_bounds_and_monotonic_in_noise() {
    double previous = 2.0;
    for (double p : {1.0, 0.95, 0.8, 0.6, 0.5}) {
        ReactionModel model{{0.5, 0.5}, {{p, 1.0 - p}, {1.0 - p, p}}};
        const double value = information_value(model);
        require(value >= 0.0 && value <= 1.0, "information value must be in [0, 1]");
        require(value <= previous + 1e-12, "information value must not grow as noise grows");
        previous = value;
    }
}

/*
{
  "責務": { "test_zero_probability_reaction": "起こらない反応が含まれても結果が変わらないことを検証する" },
  "処理": ["確率 0 の反応行を追加しても情報価値が変わらず、NaN にならないことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_zero_probability_reaction() {
    ReactionModel base{{0.5, 0.5}, {{0.9, 0.1}, {0.1, 0.9}}};
    ReactionModel padded{{0.5, 0.5}, {{0.9, 0.1}, {0.1, 0.9}, {0.0, 0.0}}};
    const double a = information_value(base);
    const double b = information_value(padded);
    require(std::isfinite(b), "zero-probability reaction must not produce NaN");
    require(near(a, b), "zero-probability reaction must not change information");
}

/*
{
  "責務": { "test_deterministic_and_input_unchanged": "同じ入力で同じ結果を返し、入力を変更しないことを検証する" },
  "処理": ["同じモデルを 2 回評価して結果が一致することを確かめる", "評価の前後で入力が変わらないことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_deterministic_and_input_unchanged() {
    ReactionModel model{{0.2, 0.3, 0.5}, {{0.6, 0.1, 0.2}, {0.3, 0.6, 0.3}, {0.1, 0.3, 0.5}}};
    const ReactionModel before = model;
    const double first = information_value(model);
    const double second = information_value(model);
    require(first == second, "same input must give the same result");
    require(model.prior == before.prior && model.likelihood == before.likelihood, "input must not change");
}

/*
{
  "責務": { "test_rejects_bad_inputs": "不正な反応モデルを invalid_argument で拒否することを検証する" },
  "処理": [
    "空の事前分布、事前分布の総和が 1 でないもの、範囲外の値、NaN と無限大を拒否する",
    "反応の行の長さ不一致、空の尤度、列の総和が 1 でないものを拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "状態": "なし" },
  "エラー": { "std::runtime_error": "期待と異なる" }
}
*/
void test_rejects_bad_inputs() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    expect_invalid([] { static_cast<void>(information_value(ReactionModel{{}, {{}}})); });
    expect_invalid([] { static_cast<void>(information_value(ReactionModel{{0.3, 0.3}, {{0.5, 0.5}, {0.5, 0.5}}})); });
    expect_invalid([] { static_cast<void>(information_value(ReactionModel{{1.5, -0.5}, {{0.5, 0.5}, {0.5, 0.5}}})); });
    expect_invalid([=] { static_cast<void>(information_value(ReactionModel{{nan, 1.0}, {{0.5, 0.5}, {0.5, 0.5}}})); });
    expect_invalid([=] { static_cast<void>(information_value(ReactionModel{{inf, 0.0}, {{0.5, 0.5}, {0.5, 0.5}}})); });
    expect_invalid([] { static_cast<void>(information_value(ReactionModel{{0.5, 0.5}, {}})); });
    expect_invalid(
        [] { static_cast<void>(information_value(ReactionModel{{0.5, 0.5}, {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}}})); });
    expect_invalid([] { static_cast<void>(information_value(ReactionModel{{0.5, 0.5}, {{0.9, 0.0}, {0.0, 0.9}}})); });
    expect_invalid([=] { validate_reaction_model(ReactionModel{{0.5, 0.5}, {{nan, 0.0}, {0.0, 1.0}}}); });
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"test_uninformative_reaction", test_uninformative_reaction},
        {"test_fully_revealing_reaction", test_fully_revealing_reaction},
        {"test_certain_prior", test_certain_prior},
        {"test_single_type", test_single_type},
        {"test_binary_channel_value", test_binary_channel_value},
        {"test_bounds_and_monotonic_in_noise", test_bounds_and_monotonic_in_noise},
        {"test_zero_probability_reaction", test_zero_probability_reaction},
        {"test_deterministic_and_input_unchanged", test_deterministic_and_input_unchanged},
        {"test_rejects_bad_inputs", test_rejects_bad_inputs},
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
