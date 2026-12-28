#pragma once

#include "kadoka/physics/physics_decision.hpp"

#include <cmath>
#include <limits>
#include <vector>

namespace kadoka::physics::detail {

// engine 内部の長さは正規化座標の100倍にする。engine の接触の許容幅が物体半径より大きくならないようにするため
inline constexpr double kEngineScale = 100.0; // #383

/* {
  "責務": { "Vec": "engine に依存しない2次元の値" },
  "フィールド": {
    "x": "x成分",
    "y": "y成分"
  }
} */
struct Vec {
    double x = 0.0;
    double y = 0.0;
};

/* {
  "責務": { "run_engine": "引力・傾斜・減衰・捕獲を共通に行い、衝突と積分だけを engine に任せる" },
  "処理": [
    "ステップごとに力を速度へ反映して engine へ渡す",
    "engine を1ステップ進め、速度の変化を衝突インパルスとする",
    "穴に入った物体を engine から取り除いて集計する"
  ],
  "引数": {
    "engine": "position・velocity・set_velocity・step・remove を持つ、engine の単位の adapter",
    "spec": "世界の定義",
    "bodies": "初期状態",
    "budget": "検査済みの上限"
  },
  "戻り値": { "observation": "結果と状態ハッシュ" }
} */
template <typename Engine>
PhysicsObservation run_engine(Engine& engine, const PhysicsWorldSpec& spec, std::vector<PhysicsBody> bodies,
                              const PhysicsBudget& budget) {
    const std::size_t target_count = spec.targets.size();
    PhysicsObservation result;
    result.move_mass.assign(target_count, 0.0);
    result.arrival_time.assign(target_count, std::numeric_limits<double>::infinity());
    result.collision_impulse.assign(target_count, 0.0);
    result.occupancy.assign(target_count, 0U);

    std::size_t remaining = bodies.size();
    const double dt = budget.fixed_dt;
    for (std::uint32_t s = 0; s < budget.max_steps && remaining > 0; ++s) {
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            PhysicsBody& body = bodies[i];
            if (!body.active) {
                continue;
            }
            double distance_sq = 0.0;
            const std::size_t k = nearest_target_index(spec, body.x, body.y, distance_sq);
            const double distance = std::sqrt(distance_sq);
            if (distance > 0.0) {
                body.vx += (spec.targets[k].x - body.x) / distance * spec.pull_acceleration * dt;
                body.vy += (spec.targets[k].y - body.y) / distance * spec.pull_acceleration * dt;
            }
            body.vx += spec.gravity_x * dt;
            body.vy += spec.gravity_y * dt;
            body.vx -= spec.drag * body.vx * dt;
            body.vy -= spec.drag * body.vy * dt;
            engine.set_velocity(i, Vec{body.vx * kEngineScale, body.vy * kEngineScale});
        }
        engine.step(dt);
        result.steps = s + 1;
        result.elapsed_time = static_cast<double>(result.steps) * dt;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            PhysicsBody& body = bodies[i];
            if (!body.active) {
                continue;
            }
            const Vec position = engine.position(i);
            const Vec velocity = engine.velocity(i);
            const double vx = velocity.x / kEngineScale;
            const double vy = velocity.y / kEngineScale;
            body.impulse += spec.body_mass * std::hypot(vx - body.vx, vy - body.vy);
            body.vx = vx;
            body.vy = vy;
            body.x = position.x / kEngineScale;
            body.y = position.y / kEngineScale;
            double distance_sq = 0.0;
            const std::size_t k = nearest_target_index(spec, body.x, body.y, distance_sq);
            const double radius = spec.targets[k].capture_radius;
            if (distance_sq > radius * radius) {
                continue;
            }
            body.active = false;
            --remaining;
            engine.remove(i);
            result.move_mass[k] += spec.body_mass;
            if (result.occupancy[k] == 0) {
                result.arrival_time[k] = result.elapsed_time;
            }
            ++result.occupancy[k];
            result.collision_impulse[k] += body.impulse;
        }
    }
    result.state_hash = hash_bodies(result.steps, bodies);
    return result;
}

} // namespace kadoka::physics::detail
