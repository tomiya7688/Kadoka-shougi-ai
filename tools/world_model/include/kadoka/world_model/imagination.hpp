#pragma once

#include <cstddef>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace kadoka::world_model {

/* {
  "責務": "ModelStep: 世界モデルが1ステップの想像で返す報酬と継続確率を表す",
  "フィールド": {
    "reward": "そのステップの報酬（有限値であること）",
    "continue_probability": "次の状態へ進む確率（0以上1以下。0は終端、1は継続）"
  }
} */
struct ModelStep {
    double reward = 0.0;
    double continue_probability = 1.0;
};

/* {
  "責務": "ModelTransition: 世界モデルの1回の遷移（次の状態と ModelStep）を表す",
  "フィールド": {
    "next_state": "遷移後の潜在状態",
    "step": "遷移に伴う報酬と継続確率（validate_model_step で検証する）"
  }
} */
template <typename State> struct ModelTransition {
    State next_state;
    ModelStep step;
};

/* {
  "責務": "ImaginedTrajectory: 想像ロールアウトの結果（状態・行動・報酬・継続確率の列）を表す",
  "フィールド": {
    "states": "初期状態を含む状態の列（長さは行動数+1）",
    "actions": "各ステップで選んだ行動（長さはホライズン）",
    "rewards": "各ステップの報酬（長さはホライズン）",
    "continuations": "各ステップの継続確率（長さはホライズン）"
  }
} */
template <typename State, typename Action> struct ImaginedTrajectory {
    std::vector<State> states;
    std::vector<Action> actions;
    std::vector<double> rewards;
    std::vector<double> continuations;
};

/* {
  "責務": "validate_model_step: 世界モデルの出力が想像計算に使える値かを検査する",
  "処理": [
    "1: 報酬が有限値かを確かめる",
    "2: 継続確率が0以上1以下（NaNを含まない）かを確かめる"
  ],
  "引数": {"step": "検査する ModelStep"},
  "戻り値": "なし",
  "エラー": "報酬が有限でない、または継続確率が[0,1]外の時は std::invalid_argument"
} */
void validate_model_step(const ModelStep& step);

/* {
  "責務": "validate_discount: 割引率と λ が [0,1] の有限値かを検査する",
  "引数": {"gamma": "割引率", "lambda": "λ-return の混合係数"},
  "戻り値": "なし",
  "エラー": "範囲外、または有限でない時は std::invalid_argument"
} */
void validate_discount(double gamma, double lambda);

/* {
  "責務": "discounted_returns: 想像した報酬列から各時刻の割引収益を求める（G_t = r_t + γ c_t G_{t+1}, G_H = 末端の価値）",
  "処理": [
    "1: 報酬・継続確率・割引率・末端の価値を検証する",
    "2: 最後のステップから逆順に割引収益を積み上げる"
  ],
  "引数": {
    "rewards": "各ステップの報酬（長さH）",
    "continuations": "各ステップの継続確率（長さH、各要素は[0,1]）",
    "gamma": "割引率（[0,1]）",
    "bootstrap_value": "ホライズン末端の価値（有限値）"
  },
  "戻り値": "各時刻 t=0..H-1 の割引収益（長さH）",
  "エラー": "長さの不一致や不正な値は std::invalid_argument"
} */
std::vector<double> discounted_returns(const std::vector<double>& rewards, const std::vector<double>& continuations,
                                       double gamma, double bootstrap_value);

/* {
  "責務": "lambda_returns: 価値推定を混ぜた λ-return を各時刻について求める（R_t = r_t + γ c_t ((1-λ) v_{t+1} + λ R_{t+1}), R_H = v_H）",
  "処理": [
    "1: 報酬・継続確率・価値・割引率と λ を検証する",
    "2: 最後のステップから逆順に λ-return を積み上げる"
  ],
  "引数": {
    "rewards": "各ステップの報酬（長さH）",
    "continuations": "各ステップの継続確率（長さH、各要素は[0,1]）",
    "values": "価値推定の列 v_0..v_H（長さH+1、有限値）",
    "gamma": "割引率（[0,1]）",
    "lambda": "混合係数（[0,1]。0は1ステップTD、1は割引収益と同じ）"
  },
  "戻り値": "各時刻 t=0..H-1 の λ-return（長さH）",
  "エラー": "長さの不一致や不正な値は std::invalid_argument"
} */
std::vector<double> lambda_returns(const std::vector<double>& rewards, const std::vector<double>& continuations,
                                   const std::vector<double>& values, double gamma, double lambda);

/* {
  "責務": "imagine_rollout: 世界モデルの内部だけで、方策に従う想像ロールアウトを行い、状態・報酬・継続確率の列を返す",
  "処理": [
    "1: ホライズンが1以上かを確かめる",
    "2: 現在の状態で方策から行動を選び、動力学で次の状態と ModelStep を得る",
    "3: ModelStep を検証してから記録し、次の状態へ進む",
    "4: ホライズン分繰り返す（実環境には触れない）"
  ],
  "引数": {
    "start": "初期状態（潜在状態）",
    "horizon": "想像するステップ数（1以上）",
    "policy": "呼び出し (const State&, std::size_t 時刻) -> Action。行動を返す",
    "dynamics": "呼び出し (const State&, const Action&) -> ModelTransition<State>。世界モデルの1ステップ"
  },
  "戻り値": "ImaginedTrajectory（状態はホライズン+1個、行動・報酬・継続確率はホライズン個）",
  "エラー": "ホライズンが0、または dynamics の出力が不正な時は std::invalid_argument"
} */
template <typename State, typename Policy, typename Dynamics>
auto imagine_rollout(const State& start, std::size_t horizon, Policy&& policy, Dynamics&& dynamics)
    -> ImaginedTrajectory<State, std::decay_t<std::invoke_result_t<Policy&, const State&, std::size_t>>> {
    using Action = std::decay_t<std::invoke_result_t<Policy&, const State&, std::size_t>>;
    if (horizon == 0)
        throw std::invalid_argument("imagine_rollout: horizon must be at least 1");

    ImaginedTrajectory<State, Action> trajectory;
    trajectory.states.reserve(horizon + 1);
    trajectory.actions.reserve(horizon);
    trajectory.rewards.reserve(horizon);
    trajectory.continuations.reserve(horizon);
    trajectory.states.push_back(start);

    for (std::size_t t = 0; t < horizon; ++t) {
        const State current = trajectory.states.back();
        Action action = policy(current, t);
        ModelTransition<State> transition = dynamics(current, action);
        validate_model_step(transition.step);
        trajectory.actions.push_back(std::move(action));
        trajectory.rewards.push_back(transition.step.reward);
        trajectory.continuations.push_back(transition.step.continue_probability);
        trajectory.states.push_back(std::move(transition.next_state));
    }
    return trajectory;
}

} // namespace kadoka::world_model
