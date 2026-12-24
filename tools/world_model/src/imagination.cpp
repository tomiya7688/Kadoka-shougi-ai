#include "kadoka/world_model/imagination.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::world_model {

namespace {

/* {
  "責務": "is_unit_interval: 値が有限で0以上1以下かを判定する（NaNは不合格）",
  "引数": {"value": "判定する値"},
  "戻り値": "[0,1] の有限値なら true"
} */
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": "check_continuations: 継続確率の列が全て [0,1] であることを確かめる",
  "引数": {"continuations": "検査する継続確率の列"},
  "戻り値": "なし",
  "エラー": "範囲外の要素があれば std::invalid_argument"
} */
void check_continuations(const std::vector<double>& continuations) {
    for (const double value : continuations) {
        if (!is_unit_interval(value))
            throw std::invalid_argument("continuation probability must be in [0, 1]");
    }
}

/* {
  "責務": "check_rewards: 報酬の列が全て有限値であることを確かめる",
  "引数": {"rewards": "検査する報酬の列"},
  "戻り値": "なし",
  "エラー": "有限でない要素があれば std::invalid_argument"
} */
void check_rewards(const std::vector<double>& rewards) {
    for (const double value : rewards) {
        if (!std::isfinite(value))
            throw std::invalid_argument("reward must be finite");
    }
}

} // namespace

// 報酬・継続確率の検証は validate_model_step に一本化する。
void validate_model_step(const ModelStep& step) {
    if (!std::isfinite(step.reward))
        throw std::invalid_argument("model reward must be finite");
    if (!is_unit_interval(step.continue_probability))
        throw std::invalid_argument("model continue_probability must be in [0, 1]");
}

void validate_discount(const double gamma, const double lambda) {
    if (!is_unit_interval(gamma))
        throw std::invalid_argument("gamma must be in [0, 1]");
    if (!is_unit_interval(lambda))
        throw std::invalid_argument("lambda must be in [0, 1]");
}

std::vector<double> discounted_returns(const std::vector<double>& rewards, const std::vector<double>& continuations,
                                       const double gamma, const double bootstrap_value) {
    if (rewards.size() != continuations.size())
        throw std::invalid_argument("rewards and continuations must have the same length");
    validate_discount(gamma, 0.0);
    if (!std::isfinite(bootstrap_value))
        throw std::invalid_argument("bootstrap_value must be finite");
    check_rewards(rewards);
    check_continuations(continuations);

    std::vector<double> returns(rewards.size());
    double next = bootstrap_value;
    for (std::size_t i = rewards.size(); i-- > 0;) {
        next = rewards[i] + gamma * continuations[i] * next;
        returns[i] = next;
    }
    return returns;
}

std::vector<double> lambda_returns(const std::vector<double>& rewards, const std::vector<double>& continuations,
                                   const std::vector<double>& values, const double gamma, const double lambda) {
    if (rewards.size() != continuations.size())
        throw std::invalid_argument("rewards and continuations must have the same length");
    if (values.size() != rewards.size() + 1)
        throw std::invalid_argument("values must have horizon+1 elements");
    validate_discount(gamma, lambda);
    check_rewards(rewards);
    check_continuations(continuations);
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument("value must be finite");
    }

    const std::size_t horizon = rewards.size();
    std::vector<double> returns(horizon);
    // R_H は末端の価値 v_H に一致する。
    double next = values[horizon];
    for (std::size_t i = horizon; i-- > 0;) {
        const double mixed = (1.0 - lambda) * values[i + 1] + lambda * next;
        next = rewards[i] + gamma * continuations[i] * mixed;
        returns[i] = next;
    }
    return returns;
}

} // namespace kadoka::world_model
