#include "kadoka/ai_technique/learning_updates.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

using kadoka::ai_technique::advantage_weight;
using kadoka::ai_technique::distillation_gradient;
using kadoka::ai_technique::ensemble_member_update;
using kadoka::ai_technique::ensemble_predict;
using kadoka::ai_technique::multi_task_loss;
using kadoka::ai_technique::n_step_return;
using kadoka::ai_technique::q_learning_target;
using kadoka::ai_technique::reinforce_logit_update;
using kadoka::ai_technique::self_play_outcome_targets;
using kadoka::ai_technique::softmax;
using kadoka::ai_technique::td0_target;
using kadoka::ai_technique::td0_update;
using kadoka::ai_technique::td_lambda_targets;
using kadoka::ai_technique::td_lambda_trace_step;
using kadoka::ai_technique::weighted_td0_update;

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <class Exception, class Fn> void expect_throw(Fn&& fn, const char* message) {
    try {
        fn();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-12;
}

// TD(0) の手計算。報酬 1、次の評価 0.5、割引 0.9、学習率 0.1（#211 仮の試験値）。
void test_td0_by_hand() {
    const double target = td0_target(1.0, 0.5, 0.9);
    expect(near(target, 1.45), "td0 target by hand");
    // 0.2 + 0.1 * (1.45 - 0.2) = 0.325
    expect(near(td0_update(0.2, target, 0.1), 0.325), "td0 update by hand");
    expect(near(td0_update(0.2, target, 1.0), target), "td0 step 1 reaches target");
}

// 合成データ: 一定の教師値へ TD(0) を繰り返すと、評価は教師値へ収束する。
void test_td0_converges_on_synthetic_target() {
    double value = 0.0;
    for (int step = 0; step < 300; ++step) {
        value = td0_update(value, 0.8, 0.1);
    }
    expect(std::abs(value - 0.8) < 1e-9, "td0 converges to the synthetic target");
}

// n-step の教師値。報酬 {1, 0, 2}、末端の評価 4、割引 0.5 で 1 + 0.5 + 0.5 = 2.0。
void test_n_step_by_hand() {
    const std::vector<double> rewards{1.0, 0.0, 2.0};
    expect(near(n_step_return(std::span<const double>(rewards), 4.0, 0.5), 2.0), "n-step by hand");
    const std::vector<double> single{3.0};
    expect(near(n_step_return(std::span<const double>(single), 2.0, 0.5), 4.0), "1-step by hand");
}

// TD(lambda)。lambda 0 は TD(0) の列 {3, 4}、lambda 0.5 は手計算の {4, 4}。
void test_td_lambda_by_hand() {
    const std::vector<double> rewards{1.0, 0.0};
    const std::vector<double> values{0.0, 2.0, 4.0};
    const std::vector<double> td0 =
        td_lambda_targets(std::span<const double>(rewards), std::span<const double>(values), 1.0, 0.0);
    expect(near(td0[0], 3.0) && near(td0[1], 4.0), "lambda 0 equals TD(0) targets");
    const std::vector<double> mixed =
        td_lambda_targets(std::span<const double>(rewards), std::span<const double>(values), 1.0, 0.5);
    expect(near(mixed[0], 4.0) && near(mixed[1], 4.0), "lambda 0.5 by hand");
    expect_throw<std::invalid_argument>(
        [&] { td_lambda_targets(std::span<const double>(rewards), std::span<const double>(rewards), 1.0, 0.5); },
        "values must be one longer than rewards");
}

// TD(lambda) の逐次更新の手計算。学習率 0.5、割引 1、lambda 0.5。
// 1 手目は局面 0 で報酬 1（TD 誤差 1）、2 手目は局面 1 で報酬 1 を受けると、評価は {0.75, 0.5, 0}。
void test_td_lambda_trace_by_hand() {
    std::vector<double> values{0.0, 0.0, 0.0};
    std::vector<double> traces{0.0, 0.0, 0.0};
    const double first =
        td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 0, 1.0, 0.0, 1.0, 0.5, 0.5);
    expect(near(first, 1.0), "first trace step error by hand");
    expect(near(values[0], 0.5) && near(values[1], 0.0), "first trace step values by hand");
    expect(near(traces[0], 0.5) && near(traces[1], 0.0), "first trace step traces by hand");
    const double second =
        td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 1, 1.0, 0.0, 1.0, 0.5, 0.5);
    expect(near(second, 1.0), "second trace step error by hand");
    expect(near(values[0], 0.75) && near(values[1], 0.5) && near(values[2], 0.0), "second trace step values by hand");
    expect(near(traces[0], 0.25) && near(traces[1], 0.5) && near(traces[2], 0.0), "second trace step traces by hand");
}

// 合成データ: lambda 0 の逐次更新は TD(0) と同じ。報酬 0.5 を繰り返すと評価は 0.5 へ収束する。
void test_td_lambda_trace_converges_on_synthetic_reward() {
    std::vector<double> values{0.0, 0.0};
    std::vector<double> traces{0.0, 0.0};
    for (int step = 0; step < 300; ++step) {
        td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 0, 0.5, 0.0, 1.0, 0.0, 0.1);
    }
    expect(std::abs(values[0] - 0.5) < 1e-9, "td lambda trace converges to the synthetic reward");
    expect(near(values[1], 0.0), "untouched state stays unchanged when lambda is 0");
}

// 拒否: 長さの違い、範囲外の添字、負の適格度、範囲外の lambda と学習率。
void test_td_lambda_trace_rejections() {
    std::vector<double> values{0.0, 0.0};
    std::vector<double> traces{0.0};
    expect_throw<std::invalid_argument>(
        [&] { td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 0, 1.0, 0.0, 1.0, 0.5, 0.5); },
        "trace size mismatch must be rejected");
    traces.assign(2, 0.0);
    expect_throw<std::invalid_argument>(
        [&] { td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 2, 1.0, 0.0, 1.0, 0.5, 0.5); },
        "state out of range must be rejected");
    traces[0] = -0.1;
    expect_throw<std::invalid_argument>(
        [&] { td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 0, 1.0, 0.0, 1.0, 0.5, 0.5); },
        "negative trace must be rejected");
    traces[0] = 0.0;
    expect_throw<std::invalid_argument>(
        [&] { td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 0, 1.0, 0.0, 1.0, 1.5, 0.5); },
        "lambda out of range must be rejected");
    expect_throw<std::invalid_argument>(
        [&] { td_lambda_trace_step(std::span<double>(values), std::span<double>(traces), 0, 1.0, 0.0, 1.0, 0.5, 0.0); },
        "zero step size must be rejected");
    expect(near(values[0], 0.0) && near(values[1], 0.0) && near(traces[0], 0.0),
           "rejected trace step must not change the state");
}

// softmax は確率の和が 1 で、大きな論理値でも有限のまま。
void test_softmax_properties() {
    const std::vector<double> logits{0.0, 0.0};
    const std::vector<double> p = softmax(std::span<const double>(logits));
    expect(near(p[0], 0.5) && near(p[1], 0.5), "equal logits give equal probabilities");
    const std::vector<double> large{1000.0, 999.0};
    const std::vector<double> q = softmax(std::span<const double>(large));
    expect(std::isfinite(q[0]) && near(q[0] + q[1], 1.0), "softmax is stable for large logits");
}

// 方策勾配の手計算。p = {0.5, 0.5}、有利さ 2、学習率 0.1（#211 仮の試験値）より {0.1, -0.1}。
void test_policy_gradient_by_hand() {
    const std::vector<double> logits{0.0, 0.0};
    const std::vector<double> up = reinforce_logit_update(std::span<const double>(logits), 0, 2.0, 0.1);
    expect(near(up[0], 0.1) && near(up[1], -0.1), "policy gradient by hand");
    expect(near(up[0] + up[1], 0.0), "logit change sums to zero");
}

// 合成データの 2 腕バンディット。腕 0 だけ報酬 1 を返すとき、腕 0 の確率が上がる。
void test_policy_learns_synthetic_bandit() {
    std::vector<double> logits{0.0, 0.0};
    const std::vector<double> before = softmax(std::span<const double>(logits));
    for (int step = 0; step < 200; ++step) {
        logits = reinforce_logit_update(std::span<const double>(logits), 0, 1.0, 0.1);
    }
    const std::vector<double> after = softmax(std::span<const double>(logits));
    expect(after[0] > before[0] && after[0] > 0.9, "policy learns the rewarded arm");
}

// 重み付き TD(0)。重み 0.5 と学習率 0.5 の積は 0.25（#211 仮の試験値）。重み 0 では変わらない。
void test_weighted_update() {
    expect(near(weighted_td0_update(0.2, 1.2, 0.5, 0.5), 0.45), "weighted td0 by hand");
    expect(near(weighted_td0_update(0.2, 1.2, 0.5, 0.0), 0.2), "zero weight leaves value unchanged");
    expect_throw<std::invalid_argument>([] { weighted_td0_update(0.0, 1.0, 0.5, -0.1); },
                                        "negative weight must be rejected");
}

// Q 学習の教師値。報酬 1、次局面の最大行動価値 0.7、割引 0.5 で 1.35。advantage 重みは手計算と上限。
void test_q_and_advantage_weight() {
    const std::vector<double> next{0.2, 0.7, 0.1};
    expect(near(q_learning_target(1.0, std::span<const double>(next), 0.5), 1.35), "q target by hand");
    expect(near(advantage_weight(0.0, 1.0, 10.0), 1.0), "zero advantage gives weight 1");
    expect(near(advantage_weight(std::log(4.0), 1.0, 10.0), 4.0), "advantage weight by hand");
    expect(near(advantage_weight(10.0, 1.0, 3.0), 3.0), "advantage weight is capped");
}

// 自己対局の教師値は手番側の視点で符号が交互に変わる。
void test_self_play_targets() {
    const std::vector<double> z = self_play_outcome_targets(3, 1.0);
    expect(near(z[0], 1.0) && near(z[1], -1.0) && near(z[2], 1.0), "self-play alternates perspective");
    expect_throw<std::invalid_argument>([] { self_play_outcome_targets(3, 1.5); }, "result above 1 must be rejected");
}

// 蒸留の勾配。同じ論理値なら 0。生徒が強い方向は教師に向かう（g0 = e/(e+1) - 1/2、温度 1）。
void test_distillation_gradient() {
    const std::vector<double> same{0.0, 0.0};
    const std::vector<double> zero =
        distillation_gradient(std::span<const double>(same), std::span<const double>(same), 1.0);
    expect(near(zero[0], 0.0) && near(zero[1], 0.0), "equal logits give zero gradient");
    const std::vector<double> student{1.0, 0.0};
    const std::vector<double> g =
        distillation_gradient(std::span<const double>(student), std::span<const double>(same), 1.0);
    const double expected = std::exp(1.0) / (std::exp(1.0) + 1.0) - 0.5;
    expect(near(g[0], expected) && near(g[1], -expected) && near(g[0] + g[1], 0.0), "distillation gradient by hand");
}

// 多課題の損失は重み付きの和。損失 {1, 2}、重み {0.5, 0.25} で 1.0。
void test_multi_task_and_ensemble() {
    const std::vector<double> losses{1.0, 2.0};
    const std::vector<double> weights{0.5, 0.25};
    expect(near(multi_task_loss(std::span<const double>(losses), std::span<const double>(weights)), 1.0),
           "multi-task loss by hand");
    const std::vector<double> members{1.0, 2.0, 3.0};
    expect(near(ensemble_predict(std::span<const double>(members)), 2.0), "ensemble mean by hand");
    expect(near(ensemble_member_update(0.2, 1.2, 0.5, false), 0.2), "excluded member is unchanged");
    expect(near(ensemble_member_update(0.2, 1.2, 0.5, true), 0.7), "included member learns");
}

// 拒否の経路。範囲外の割引・学習率、空の列、添字の範囲外、有限でない値。
void test_rejections() {
    expect_throw<std::invalid_argument>([] { td0_target(1.0, 0.0, 1.5); }, "discount above 1 must be rejected");
    expect_throw<std::invalid_argument>([] { td0_update(0.0, 1.0, 0.0); }, "zero step size must be rejected");
    expect_throw<std::invalid_argument>([] { td0_update(0.0, 1.0, 1.5); }, "step size above 1 must be rejected");
    expect_throw<std::invalid_argument>([] { td0_target(std::nan(""), 0.0, 0.5); }, "nan reward must be rejected");
    const std::vector<double> empty;
    expect_throw<std::invalid_argument>([&] { n_step_return(std::span<const double>(empty), 0.0, 0.5); },
                                        "empty rewards must be rejected");
    expect_throw<std::invalid_argument>([&] { softmax(std::span<const double>(empty)); },
                                        "empty logits must be rejected");
    const std::vector<double> logits{0.0, 0.0};
    expect_throw<std::invalid_argument>([&] { reinforce_logit_update(std::span<const double>(logits), 2, 1.0, 0.1); },
                                        "action out of range must be rejected");
    expect_throw<std::invalid_argument>([&] { reinforce_logit_update(std::span<const double>(logits), 0, 1.0, 0.0); },
                                        "zero learning rate must be rejected");
    expect_throw<std::invalid_argument>(
        [&] { reinforce_logit_update(std::span<const double>(logits), 0, std::nan(""), 0.1); },
        "nan advantage must be rejected");
}

} // namespace

int main() {
    try {
        test_td0_by_hand();
        test_td0_converges_on_synthetic_target();
        test_n_step_by_hand();
        test_td_lambda_by_hand();
        test_td_lambda_trace_by_hand();
        test_td_lambda_trace_converges_on_synthetic_reward();
        test_td_lambda_trace_rejections();
        test_softmax_properties();
        test_policy_gradient_by_hand();
        test_policy_learns_synthetic_bandit();
        test_weighted_update();
        test_q_and_advantage_weight();
        test_self_play_targets();
        test_distillation_gradient();
        test_multi_task_and_ensemble();
        test_rejections();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_ai_technique_learning_updates_test passed\n";
    return 0;
}
