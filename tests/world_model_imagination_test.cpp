#include "kadoka/world_model/imagination.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::world_model::discounted_returns;
using kadoka::world_model::imagine_rollout;
using kadoka::world_model::ImaginedTrajectory;
using kadoka::world_model::lambda_returns;
using kadoka::world_model::ModelStep;
using kadoka::world_model::ModelTransition;
using kadoka::world_model::validate_discount;
using kadoka::world_model::validate_model_step;

/* {
  "責務": "require: Releaseでも検証条件を評価し、失敗時に理由を報告する",
  "引数": {"condition": "期待する条件", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの実数が許容誤差内で等しいかを判定する",
  "引数": {"a": "比較する値", "b": "比較する値", "tolerance": "許容誤差"},
  "戻り値": "差が許容誤差以内なら true"
} */
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "expect_invalid: 処理が std::invalid_argument で拒否されることを確かめる",
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "拒否されなければ std::runtime_error"
} */
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "test_discounted_returns: 割引収益の手計算と継続確率0による打ち切りを検証する",
  "処理": [
    "1: r={1,2,3}, c={1,1,1}, γ=0.5, 末端4 の手計算値と比べる",
    "2: 途中の継続確率0で後ろの価値が切れることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし"
} */
void test_discounted_returns() {
    const auto returns = discounted_returns({1.0, 2.0, 3.0}, {1.0, 1.0, 1.0}, 0.5, 4.0);
    require(returns.size() == 3, "discounted_returns length");
    // G2 = 3 + 0.5*4 = 5, G1 = 2 + 0.5*5 = 4.5, G0 = 1 + 0.5*4.5 = 3.25
    require(near(returns[2], 5.0) && near(returns[1], 4.5) && near(returns[0], 3.25),
            "discounted_returns hand-computed values");

    const auto cut = discounted_returns({1.0, 2.0, 3.0}, {1.0, 0.0, 1.0}, 0.5, 4.0);
    // G2 = 3 + 0.5*4 = 5, G1 = 2 + 0 = 2 (打ち切り), G0 = 1 + 0.5*2 = 2
    require(near(cut[2], 5.0) && near(cut[1], 2.0) && near(cut[0], 2.0), "continuation 0 cuts the tail");

    require(discounted_returns({}, {}, 0.9, 7.0).empty(), "empty horizon gives no returns");
}

/* {
  "責務": "test_lambda_returns: λ=0 が1ステップTD、λ=1 が割引収益と一致することを検証する",
  "処理": [
    "1: λ=0 で R_t = r_t + γ c_t v_{t+1} になることを確かめる",
    "2: λ=1 で割引収益（末端は v_H）と一致することを確かめる",
    "3: 手計算の混合例 r={1}, v={0,10}, γ=1, λ=0.5 で 11 になることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし"
} */
void test_lambda_returns() {
    const std::vector<double> rewards{1.0, 2.0, 3.0};
    const std::vector<double> continuations{1.0, 0.5, 1.0};
    const std::vector<double> values{0.5, 1.5, 2.5, 4.0};
    const double gamma = 0.9;

    const auto td = lambda_returns(rewards, continuations, values, gamma, 0.0);
    for (std::size_t t = 0; t < rewards.size(); ++t) {
        const double expected = rewards[t] + gamma * continuations[t] * values[t + 1];
        require(near(td[t], expected), "lambda=0 equals one-step TD");
    }

    const auto mc = lambda_returns(rewards, continuations, values, gamma, 1.0);
    const auto discounted = discounted_returns(rewards, continuations, gamma, values.back());
    for (std::size_t t = 0; t < rewards.size(); ++t)
        require(near(mc[t], discounted[t]), "lambda=1 equals discounted return with bootstrap");

    const auto mixed = lambda_returns({1.0}, {1.0}, {0.0, 10.0}, 1.0, 0.5);
    // R0 = 1 + 1*((1-0.5)*10 + 0.5*10) = 11
    require(near(mixed[0], 11.0), "mixed lambda hand-computed value");
}

/* {
  "責務": "test_invalid_inputs: 不正な割引率・報酬・継続確率・長さを拒否することを検証する",
  "処理": [
    "1: 割引率と λ の範囲外・NaNを拒否する",
    "2: 報酬の非有限値と継続確率の範囲外を拒否する",
    "3: 長さの不一致を拒否する"
  ],
  "引数": {},
  "戻り値": "なし"
} */
void test_invalid_inputs() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    expect_invalid([] { validate_discount(-0.1, 0.0); }, "gamma below 0 must be rejected");
    expect_invalid([] { validate_discount(1.1, 0.0); }, "gamma above 1 must be rejected");
    expect_invalid([nan] { validate_discount(nan, 0.0); }, "NaN gamma must be rejected");
    expect_invalid([] { validate_discount(0.9, 1.5); }, "lambda above 1 must be rejected");
    validate_discount(0.0, 1.0);

    expect_invalid([inf] { validate_model_step(ModelStep{inf, 1.0}); }, "infinite reward must be rejected");
    expect_invalid([nan] { validate_model_step(ModelStep{nan, 1.0}); }, "NaN reward must be rejected");
    expect_invalid([] { validate_model_step(ModelStep{0.0, 1.01}); }, "continue above 1 must be rejected");
    expect_invalid([] { validate_model_step(ModelStep{0.0, -0.01}); }, "continue below 0 must be rejected");
    validate_model_step(ModelStep{-3.0, 0.0});

    expect_invalid([] { discounted_returns({1.0}, {1.0, 1.0}, 0.9, 0.0); }, "length mismatch must be rejected");
    expect_invalid([] { discounted_returns({1.0}, {2.0}, 0.9, 0.0); }, "continuation above 1 must be rejected");
    expect_invalid([] { lambda_returns({1.0}, {1.0}, {0.0}, 0.9, 0.5); }, "values need horizon+1 elements");
    expect_invalid([nan] { lambda_returns({1.0}, {1.0}, {0.0, nan}, 0.9, 0.5); }, "NaN value must be rejected");
    expect_invalid([] { discounted_returns({1.0}, {1.0}, 0.9, std::numeric_limits<double>::infinity()); },
                   "infinite bootstrap must be rejected");
}

/* {
  "責務": "test_imagine_rollout: 想像ロールアウトの状態遷移・記録・実行回数を検証する",
  "処理": [
    "1: 行動を時刻+1とし、状態が加算される toy 世界モデルで手計算と比べる",
    "2: ホライズン0と不正な ModelStep を拒否する",
    "3: 動力学の呼び出し回数がホライズンと一致することを確かめる"
  ],
  "引数": {},
  "戻り値": "なし"
} */
void test_imagine_rollout() {
    int dynamics_calls = 0;
    const auto policy = [](const int& /*state*/, const std::size_t t) { return static_cast<int>(t) + 1; };
    const auto dynamics = [&dynamics_calls](const int& state, const int& action) {
        ++dynamics_calls;
        return ModelTransition<int>{state + action, ModelStep{static_cast<double>(action), 1.0}};
    };

    const ImaginedTrajectory<int, int> trajectory = imagine_rollout(0, 3, policy, dynamics);
    require(trajectory.states == std::vector<int>({0, 1, 3, 6}), "states follow the toy dynamics");
    require(trajectory.actions == std::vector<int>({1, 2, 3}), "actions follow the policy");
    require(trajectory.rewards == std::vector<double>({1.0, 2.0, 3.0}), "rewards are recorded per step");
    require(trajectory.continuations == std::vector<double>({1.0, 1.0, 1.0}), "continuations are recorded");
    require(dynamics_calls == 3, "dynamics is called once per imagined step");

    expect_invalid([&] { imagine_rollout(0, 0, policy, dynamics); }, "horizon 0 must be rejected");

    const auto bad_dynamics = [](const int& state, const int& action) {
        return ModelTransition<int>{state + action, ModelStep{0.0, 2.0}};
    };
    expect_invalid([&] { imagine_rollout(0, 2, policy, bad_dynamics); },
                   "invalid model output must be rejected during rollout");
}

} // namespace

int main() {
    try {
        test_discounted_returns();
        test_lambda_returns();
        test_invalid_inputs();
        test_imagine_rollout();
    } catch (const std::exception& error) {
        std::cerr << "world_model_imagination_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "world_model_imagination_test passed\n";
    return 0;
}
