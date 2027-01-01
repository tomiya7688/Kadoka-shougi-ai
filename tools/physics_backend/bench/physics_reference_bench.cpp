#include "kadoka/physics/physics_reference_world.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

using kadoka::physics::BodyMode;
using kadoka::physics::PhysicsBackend;
using kadoka::physics::PhysicsBodyDesc;
using kadoka::physics::PhysicsWorldConfig;
using kadoka::physics::ReferencePhysicsWorld;
using kadoka::physics::ShapeKind;
using kadoka::physics::Vec3;

/* { "責務": "計測用の実行条件と球の剛体を並べた参照実装を作る", "処理": ["fixed_dt 1/60 と重力 -9.8 の条件を作る", "床の上に球を body_count 個、重ならないように並べる"], "引数": { "body_count": "剛体数", "steps": "実行する step 数" }, "戻り値": { "world": "初期状態の参照実装" }, "副作用": {}, "エラー": {}, "補足": ["値は #384 本文の Fixed timestep の例と Performance budget に従う"] } */
ReferencePhysicsWorld make_world(std::uint32_t body_count, std::uint32_t steps) {
    PhysicsWorldConfig config;
    config.backend = PhysicsBackend::kAuto;
    config.gravity = Vec3{0.0, -9.8, 0.0}; // 標準重力の値（#384 本文に数値の記載なし）
    config.fixed_dt = 1.0 / 60.0;          // (#384)
    config.steps = steps;
    config.seed = 1;
    ReferencePhysicsWorld world(config);
    for (std::uint32_t id = 0; id < body_count; ++id) {
        PhysicsBodyDesc body;
        body.id = id;
        body.shape.kind = ShapeKind::kSphere;
        body.shape.radius = 0.5;
        body.position = Vec3{static_cast<double>(id) * 1.5, 2.0, 0.0};
        body.mass = 1.0;
        body.friction = 0.5;
        body.restitution = 0.2;
        body.mode = BodyMode::kDynamic;
        world.add_body(body);
    }
    return world;
}

} // namespace

/* { "責務": "参照実装の step 時間を計測して標準出力へ表示する", "処理": ["60・120・240 step と 32・64・128 剛体の組み合わせごとに、構築を除いた step の時間を測る", "結果を1行ずつ表示する"], "引数": {}, "戻り値": { "exit_code": "常に 0" }, "副作用": { "標準出力": "計測結果を出す" }, "エラー": {}, "補足": ["時間は環境に依るため、値の検査は行わない"] } */
int main() {
    const std::vector<std::uint32_t> step_counts = {60, 120, 240};
    const std::vector<std::uint32_t> body_counts = {32, 64, 128};
    for (const std::uint32_t steps : step_counts) {
        for (const std::uint32_t bodies : body_counts) {
            ReferencePhysicsWorld world = make_world(bodies, steps);
            const auto start = std::chrono::steady_clock::now();
            world.step(steps);
            const auto end = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(end - start).count();
            std::cout << "steps=" << steps << " bodies=" << bodies << " ms=" << ms << '\n';
        }
    }
    return 0;
}
