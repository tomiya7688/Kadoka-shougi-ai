#include "kadoka/physics_decision/physics_decision_backend.hpp"

#include <cmath>
#include <set>
#include <stdexcept>

namespace kadoka::physics_decision {

namespace {

/* {"責務": "is_finite_positive: 値が0より大きい有限値かを判定する", "引数": {"value": "判定する値"}, "戻り値": "条件を満たせば true"} */
bool is_finite_positive(double value) {
    return std::isfinite(value) && value > 0.0;
}

} // namespace

/* {"責務": "validate_world_spec: PhysicsWorldSpec の各値と穴の整合を検査する", "処理": "寸法・重力・反発・body 数を見てから、穴ごとに領域内か・半径が正か・move_index が重複しないかを確認する", "引数": {"spec": "検査する設定"}, "戻り値": "なし", "エラー": "不正なら std::invalid_argument"} */
void validate_world_spec(const PhysicsWorldSpec& spec) {
    if (!is_finite_positive(spec.width) || !is_finite_positive(spec.height)) {
        throw std::invalid_argument("physics: width と height は0より大きい有限値である必要があります");
    }
    if (!std::isfinite(spec.gravity)) {
        throw std::invalid_argument("physics: gravity は有限値である必要があります");
    }
    if (!std::isfinite(spec.restitution) || spec.restitution < 0.0 || spec.restitution > 1.0) {
        throw std::invalid_argument("physics: restitution は0以上1以下である必要があります");
    }
    if (spec.body_count == 0) {
        throw std::invalid_argument("physics: body_count は1以上である必要があります");
    }
    if (spec.targets.empty()) {
        throw std::invalid_argument("physics: targets は1つ以上必要です");
    }
    std::set<std::uint32_t> seen_moves;
    for (const PhysicsTarget& target : spec.targets) {
        if (!std::isfinite(target.x) || !std::isfinite(target.y)) {
            throw std::invalid_argument("physics: 穴の座標は有限値である必要があります");
        }
        if (target.x < 0.0 || target.x > spec.width || target.y < 0.0 || target.y > spec.height) {
            throw std::invalid_argument("physics: 穴が領域の外にあります");
        }
        if (!is_finite_positive(target.radius)) {
            throw std::invalid_argument("physics: 穴の半径は0より大きい有限値である必要があります");
        }
        if (!seen_moves.insert(target.move_index).second) {
            throw std::invalid_argument("physics: move_index が重複しています");
        }
    }
}

/* {"責務": "validate_for_run: 1回の run の budget が spec と reset の seed に合うかを検査する", "処理": "spec を検査し、ステップ数・刻み幅・body 上限・seed の一致を確認する", "引数": {"spec": "reset に渡した設定", "budget": "run に渡す上限", "reset_seed": "reset に渡した seed"}, "戻り値": "なし", "エラー": "不正なら std::invalid_argument"} */
void validate_for_run(const PhysicsWorldSpec& spec, const PhysicsBudget& budget, std::uint64_t reset_seed) {
    validate_world_spec(spec);
    if (budget.max_steps == 0) {
        throw std::invalid_argument("physics: max_steps は1以上である必要があります");
    }
    if (!is_finite_positive(budget.fixed_dt)) {
        throw std::invalid_argument("physics: fixed_dt は0より大きい有限値である必要があります");
    }
    if (budget.max_bodies < spec.body_count) {
        throw std::invalid_argument("physics: max_bodies は body_count 以上である必要があります");
    }
    if (budget.seed != reset_seed) {
        throw std::invalid_argument("physics: budget.seed は reset の seed と一致する必要があります");
    }
}

} // namespace kadoka::physics_decision
