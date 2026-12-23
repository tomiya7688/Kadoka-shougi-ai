#include "kadoka/world_model/world_model_planning.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::world_model::ActionValue;
using kadoka::world_model::plan_lookahead;
using kadoka::world_model::PlanningRequest;
using kadoka::world_model::TransitionResult;

// 失敗した検査の回数。0 なら全部成功
int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗として記録し、メッセージを標準エラーへ出す" },
  "引数": {
    "condition": "確かめる条件",
    "message": "失敗時に出す説明"
  },
  "副作用": { "failures": "失敗のときに加算する" }
}
*/
void check(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

/*
{
  "責務": { "near": "2 つの浮動小数点数が許容誤差の範囲で等しいかを判定する" },
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": { "equal": "差の絶対値が許容誤差以下なら true" }
}
*/
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": { "toy_model": "状態の第 0 成分を x、行動を a とし、報酬 x + a、次の状態 x + 1 を返す検査用の世界モデルを作る" },
  "戻り値": { "model": "検査用の遷移関数" },
  "補足": ["報酬が状態に依存するため、先読みの段数で期待値が変わることを確かめられる"]
}
*/
kadoka::world_model::TransitionFn toy_model() {
    return [](const std::vector<double>& state, std::uint32_t action) {
        const double x = state.at(0);
        return TransitionResult{{x + 1.0}, x + static_cast<double>(action)};
    };
}

/*
{
  "責務": { "make_request": "根の状態と候補と深さから先読みの要求を作る" },
  "引数": {
    "root": "根の状態",
    "candidates": "候補集合",
    "depth": "先読みの深さ"
  },
  "戻り値": { "request": "先読みの要求" }
}
*/
PlanningRequest make_request(std::vector<double> root, std::vector<std::uint32_t> candidates, std::int32_t depth) {
    return PlanningRequest{std::move(root), std::move(candidates), depth};
}

/*
{
  "責務": { "test_depth_zero": "深さ 0 では model を呼ばず、全候補の値が 0 で候補の順に返ることを確かめる" },
  "処理": ["候補 {1, 0} で深さ 0 を実行し、値と並びを検査する"]
}
*/
void test_depth_zero() {
    // 呼ばれたら失敗するモデル。深さ 0 では呼ばれないことを確かめる
    kadoka::world_model::TransitionFn never = [](const std::vector<double>&, std::uint32_t) -> TransitionResult {
        throw std::logic_error("model must not be called at depth 0");
    };
    const auto values = plan_lookahead(never, make_request({0.0}, {1, 0}, 0));
    check(values.size() == 2, "depth 0 returns one value per candidate");
    check(values.size() == 2 && values[0].action == 1 && values[1].action == 0, "depth 0 keeps candidate order");
    check(values.size() == 2 && near(values[0].value, 0.0) && near(values[1].value, 0.0), "depth 0 values are zero");
}

/*
{
  "責務": { "test_hand_computed_depths": "toy_model で depth 1 から 3 までの期待値を手計算の値と比べる" },
  "処理": [
    "depth 1 は即時報酬 0 と 1 を返す",
    "depth 2 は 1.5 と 2.5 を返す（次の状態の平均 1.5 を加える）",
    "depth 3 は 4.0 と 5.0 を返す"
  ]
}
*/
void test_hand_computed_depths() {
    const auto model = toy_model();
    const auto d1 = plan_lookahead(model, make_request({0.0}, {0, 1}, 1));
    check(d1.size() == 2 && near(d1[0].value, 0.0) && near(d1[1].value, 1.0), "depth 1 equals immediate reward");

    const auto d2 = plan_lookahead(model, make_request({0.0}, {0, 1}, 2));
    check(d2.size() == 2 && near(d2[0].value, 1.5) && near(d2[1].value, 2.5), "depth 2 equals hand computed values");

    const auto d3 = plan_lookahead(model, make_request({0.0}, {0, 1}, 3));
    check(d3.size() == 2 && near(d3[0].value, 4.0) && near(d3[1].value, 5.0), "depth 3 equals hand computed values");
}

/*
{
  "責務": { "test_deterministic_and_order": "同じ入力で同じ結果になり、候補の並びが結果の並びに一致することを確かめる" }
}
*/
void test_deterministic_and_order() {
    const auto model = toy_model();
    const auto first = plan_lookahead(model, make_request({2.0}, {3, 1, 2}, 2));
    const auto second = plan_lookahead(model, make_request({2.0}, {3, 1, 2}, 2));
    check(first.size() == 3, "result has one entry per candidate");
    bool same = first.size() == second.size();
    for (std::size_t i = 0; same && i < first.size(); ++i) {
        same = first[i].action == second[i].action && first[i].value == second[i].value;
    }
    check(same, "same input returns same result");
    check(first.size() == 3 && first[0].action == 3 && first[1].action == 1 && first[2].action == 2,
          "result keeps candidate order");
}

/*
{
  "責務": { "expect_throw": "関数が指定の例外を投げることを確かめ、結果を記録する" },
  "引数": {
    "message": "失敗時に出す説明"
  },
  "処理": ["try 内で処理を実行し、指定型の例外を捕まえたら成功とする"]
}
*/
template <typename Exception, typename Function> void expect_throw(Function&& function, const char* message) {
    try {
        static_cast<void>(function());
    } catch (const Exception&) {
        return;
    } catch (...) {
        check(false, message);
        return;
    }
    check(false, message);
}

/*
{
  "責務": { "test_input_rejection": "空の model、負の深さ、空の候補、非有限の根状態を std::invalid_argument で拒否することを確かめる" }
}
*/
void test_input_rejection() {
    const auto model = toy_model();
    expect_throw<std::invalid_argument>(
        [] { return plan_lookahead(kadoka::world_model::TransitionFn{}, make_request({0.0}, {0}, 1)); },
        "empty model is rejected");
    expect_throw<std::invalid_argument>([&] { return plan_lookahead(model, make_request({0.0}, {0}, -1)); },
                                        "negative depth is rejected");
    expect_throw<std::invalid_argument>([&] { return plan_lookahead(model, make_request({0.0}, {}, 1)); },
                                        "empty candidates are rejected");
    expect_throw<std::invalid_argument>(
        [&] { return plan_lookahead(model, make_request({std::numeric_limits<double>::quiet_NaN()}, {0}, 1)); },
        "NaN root state is rejected");
    expect_throw<std::invalid_argument>(
        [&] { return plan_lookahead(model, make_request({std::numeric_limits<double>::infinity()}, {0}, 1)); },
        "infinite root state is rejected");
}

/*
{
  "責務": { "test_model_output_rejection": "model が返した非有限の報酬や次の状態を std::runtime_error で拒否することを確かめる" }
}
*/
void test_model_output_rejection() {
    const auto nan_reward = [](const std::vector<double>&, std::uint32_t) {
        return TransitionResult{{0.0}, std::numeric_limits<double>::quiet_NaN()};
    };
    expect_throw<std::runtime_error>([&] { return plan_lookahead(nan_reward, make_request({0.0}, {0}, 1)); },
                                     "NaN reward from model is rejected");

    const auto inf_state = [](const std::vector<double>&, std::uint32_t) {
        return TransitionResult{{std::numeric_limits<double>::infinity()}, 0.0};
    };
    expect_throw<std::runtime_error>([&] { return plan_lookahead(inf_state, make_request({0.0}, {0}, 2)); },
                                     "infinite next state from model is rejected");
}

/*
{
  "責務": { "test_overflow_rejection": "途中の和が溢れて無限大になった結果を返さず、std::runtime_error で拒否することを確かめる" },
  "処理": [
    "報酬 1e308 の model で深さ 1 は有限値を返すことを確かめる",
    "同じ model で深さ 2 は和が溢れるため拒否されることを確かめる"
  ]
}
*/
void test_overflow_rejection() {
    const auto big = [](const std::vector<double>&, std::uint32_t) { return TransitionResult{{0.0}, 1e308}; };
    const auto d1 = plan_lookahead(big, make_request({0.0}, {0}, 1));
    check(d1.size() == 1 && std::isfinite(d1[0].value), "depth 1 with large finite reward stays finite");
    expect_throw<std::runtime_error>([&] { return plan_lookahead(big, make_request({0.0}, {0, 1}, 2)); },
                                     "overflowing planning result is rejected");
}

} // namespace

/*
{
  "責務": { "main": "世界モデル上の先読みの検査を順に実行し、失敗が 1 つでもあれば非 0 で終了する" },
  "戻り値": { "exit_code": "全検査が成功なら 0、失敗があれば 1" }
}
*/
int main() {
    test_depth_zero();
    test_hand_computed_depths();
    test_deterministic_and_order();
    test_input_rejection();
    test_model_output_rejection();
    test_overflow_rejection();
    if (failures != 0) {
        std::cerr << failures << " world model planning check(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "world_model_planning_test passed\n";
    return EXIT_SUCCESS;
}
