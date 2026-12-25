#include "kadoka/physics/physics_reference_world.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::physics::BodyMode;
using kadoka::physics::BodySnapshot;
using kadoka::physics::PhysicsBackend;
using kadoka::physics::PhysicsBodyDesc;
using kadoka::physics::PhysicsSnapshot;
using kadoka::physics::PhysicsWorldConfig;
using kadoka::physics::ReferencePhysicsWorld;
using kadoka::physics::ShapeKind;
using kadoka::physics::Vec3;

// 失敗件数を数える
int failures = 0;

/* { "責務": "条件が成り立つことを確認し、成り立たなければ失敗件数を増やす", "処理": ["条件が偽なら名前を標準出力へ出し、失敗件数を1増やす"], "引数": { "condition": "確認する条件", "name": "失敗時に表示する検査名" }, "戻り値": {}, "副作用": { "failures": "失敗時に件数を増やす" }, "エラー": {}, "補足": [] } */
void check(bool condition, const std::string& name) {
    if (!condition) {
        ++failures;
        std::cout << "FAILED: " << name << '\n';
    }
}

/* { "責務": "2つの実数が許容誤差以内で等しいかを判定する", "処理": ["差の絶対値を許容誤差と比べる"], "引数": { "a": "実数", "b": "実数", "tolerance": "許容誤差" }, "戻り値": { "near": "許容誤差以内なら true" }, "副作用": {}, "エラー": {}, "補足": [] } */
bool near(double a, double b, double tolerance) {
    return std::fabs(a - b) <= tolerance;
}

/* { "責務": "床と無重力の実行条件を作る", "処理": ["gravity を引数で受け取り、fixed_dt 1/60、steps 120 を入れた条件を返す"], "引数": { "gravity_y": "重力の y 成分（m/s^2）", "steps": "step 数" }, "戻り値": { "config": "実行条件" }, "副作用": {}, "エラー": {}, "補足": ["fixed_dt と steps の例は #384 本文の Fixed timestep の例に従う"] } */
PhysicsWorldConfig make_config(double gravity_y, std::uint32_t steps) {
    PhysicsWorldConfig config;
    config.backend = PhysicsBackend::kAuto;
    config.gravity = Vec3{0.0, gravity_y, 0.0};
    config.fixed_dt = 1.0 / 60.0; // (#384)
    config.steps = steps;
    config.seed = 7;
    return config;
}

/* { "責務": "dynamic な球の剛体を作る", "処理": ["id と位置・速度・物性を入れた球を返す"], "引数": { "id": "剛体の識別子", "position": "初期位置", "radius": "半径（m）", "mass": "質量（kg）", "restitution": "反発係数", "friction": "摩擦係数" }, "戻り値": { "body": "球の剛体" }, "副作用": {}, "エラー": {}, "補足": [] } */
PhysicsBodyDesc make_sphere(std::uint32_t id, Vec3 position, double radius, double mass, double restitution,
                            double friction) {
    PhysicsBodyDesc body;
    body.id = id;
    body.shape.kind = ShapeKind::kSphere;
    body.shape.radius = radius;
    body.position = position;
    body.mass = mass;
    body.restitution = restitution;
    body.friction = friction;
    body.mode = BodyMode::kDynamic;
    return body;
}

/* { "責務": "関数が std::invalid_argument を投げるかを確認する", "処理": ["関数を実行し、投げた場合だけ true を返す"], "引数": { "fn": "確認する処理" }, "戻り値": { "thrown": "invalid_argument を投げたら true" }, "副作用": {}, "エラー": {}, "補足": ["他の例外は通過させる"] } */
template <typename Fn> bool throws_invalid(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* { "責務": "自由落下が閉形式の解と一致することを確認する", "処理": ["重力のみの球を床に触れない高さから落とし、n step 後の高さを閉形式と比べる", "semi-implicit Euler では y_n = y_0 - g dt^2 n(n+1)/2 になる"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_free_fall_closed_form() {
    const double g = 10.0;
    const std::uint32_t steps = 120;
    PhysicsWorldConfig config = make_config(-g, steps);
    ReferencePhysicsWorld world(config);
    world.add_body(make_sphere(1, Vec3{0.0, 100.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    world.step(steps);
    const double dt = config.fixed_dt;
    const double expected = 100.0 - g * dt * dt * steps * (steps + 1) / 2.0;
    const PhysicsSnapshot snap = world.snapshot();
    check(snap.bodies.size() == 1, "自由落下: 剛体が1つ");
    check(near(snap.bodies[0].position.y, expected, 1e-9), "自由落下: 閉形式の高さと一致する");
    check(near(snap.bodies[0].linear_velocity.y, -g * dt * steps, 1e-9), "自由落下: 速度が g t で増える");
}

/* { "責務": "床に触れた球が床より下へ沈まないことを確認する", "処理": ["反発 0 の球を床の上から落とし、全 step で中心が半径以上にあることを確認する", "最後は床の上で静止することを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_floor_contact() {
    ReferencePhysicsWorld world(make_config(-9.8, 240));
    world.add_body(make_sphere(1, Vec3{0.0, 1.0, 0.0}, 0.5, 2.0, 0.0, 0.5));
    bool never_below = true;
    for (int i = 0; i < 240; ++i) {
        world.step(1);
        if (world.snapshot().bodies[0].position.y < 0.5 - 1e-12) {
            never_below = false;
        }
    }
    check(never_below, "床: 球が床の下へ沈まない");
    check(near(world.snapshot().bodies[0].position.y, 0.5, 1e-9), "床: 最後は半径の高さで静止する");
}

/* { "責務": "反発係数と摩擦が速度変化の上限どおりに働くことを確認する", "処理": ["反発 0.5 の球が床へ速度 -1 で当たった時、反発後の速さが 0.5 になることを確認する", "水平速度が摩擦の上限だけ減ることを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_restitution_and_friction() {
    ReferencePhysicsWorld bounce(make_config(0.0, 1));
    bounce.add_body(make_sphere(1, Vec3{0.0, 0.5, 0.0}, 0.5, 1.0, 0.5, 0.0));
    bounce.apply_impulse(1, Vec3{0.0, -1.0, 0.0});
    bounce.step(1);
    check(near(bounce.snapshot().bodies[0].linear_velocity.y, 0.5, 1e-12), "反発: 反発後の速さは 0.5");

    // 法線の速さ 1、反発 0、摩擦 0.5 なら、水平速度 2 は上限 0.5 だけ減って 1.5 になる
    ReferencePhysicsWorld slide(make_config(0.0, 1));
    slide.add_body(make_sphere(1, Vec3{0.0, 0.5, 0.0}, 0.5, 1.0, 0.0, 0.5));
    slide.apply_impulse(1, Vec3{2.0, -1.0, 0.0});
    slide.step(1);
    check(near(slide.snapshot().bodies[0].linear_velocity.x, 1.5, 1e-12), "摩擦: 水平速度は上限だけ減る");
}

/* { "責務": "impulse と force の適用が質量と時間に従うことを確認する", "処理": ["impulse は速度を impulse / 質量だけ変える", "force は次の1 step だけ効き、その後は効かないことを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_impulse_and_force() {
    PhysicsWorldConfig config = make_config(0.0, 2);
    ReferencePhysicsWorld world(config);
    world.add_body(make_sphere(1, Vec3{0.0, 10.0, 0.0}, 0.5, 2.0, 0.0, 0.0));
    world.apply_impulse(1, Vec3{4.0, 0.0, 0.0});
    check(near(world.snapshot().bodies[0].linear_velocity.x, 2.0, 1e-12), "impulse: 速度は impulse / 質量");

    ReferencePhysicsWorld pushed(config);
    pushed.add_body(make_sphere(1, Vec3{0.0, 10.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    pushed.apply_force(1, Vec3{0.0, 10.0, 0.0});
    pushed.step(1);
    const double dt = config.fixed_dt;
    check(near(pushed.snapshot().bodies[0].linear_velocity.y, 10.0 * dt, 1e-12), "force: 次の1 step だけ加速する");
    pushed.step(1);
    check(near(pushed.snapshot().bodies[0].linear_velocity.y, 10.0 * dt, 1e-12), "force: 次の step では効かない");
}

/* { "責務": "実行条件・剛体の検査と予算の拒否を確認する", "処理": ["不正な実行条件、未対応の backend、未対応の形状と mode、id の重複、剛体数超過、step 予算超過を拒否することを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_rejections() {
    PhysicsWorldConfig jolt = make_config(-9.8, 10);
    jolt.backend = PhysicsBackend::kJolt;
    check(throws_invalid([&] { ReferencePhysicsWorld w(jolt); }), "拒否: 参照実装は kJolt を受け付けない");
    check(throws_invalid([] { ReferencePhysicsWorld w(make_config(-9.8, 0)); }), "拒否: steps が 0 の条件");

    ReferencePhysicsWorld world(make_config(-9.8, 5));
    PhysicsBodyDesc box = make_sphere(1, Vec3{0.0, 1.0, 0.0}, 0.5, 1.0, 0.0, 0.0);
    box.shape.kind = ShapeKind::kBox;
    box.shape.half_extents = Vec3{0.5, 0.5, 0.5};
    check(throws_invalid([&] { world.add_body(box); }), "拒否: box は参照実装で扱わない");

    PhysicsBodyDesc fixed = make_sphere(2, Vec3{0.0, 1.0, 0.0}, 0.5, 0.0, 0.0, 0.0);
    fixed.mode = BodyMode::kStatic;
    check(throws_invalid([&] { world.add_body(fixed); }), "拒否: static は参照実装で扱わない");

    world.add_body(make_sphere(3, Vec3{0.0, 1.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    check(throws_invalid([&] { world.add_body(make_sphere(3, Vec3{1.0, 1.0, 0.0}, 0.5, 1.0, 0.0, 0.0)); }),
          "拒否: id の重複");
    check(throws_invalid([&] { world.apply_force(99, Vec3{}); }), "拒否: 未登録の id への力");

    world.step(3);
    check(throws_invalid([&] { world.step(3); }), "拒否: step 予算の超過");
    check(throws_invalid([&] { world.step(0); }), "拒否: step 数が 0");
    world.step(2);
    check(world.completed_steps() == 5, "予算: 予算ちょうどまでは進む");

    ReferencePhysicsWorld crowded(make_config(-9.8, 1));
    for (std::uint32_t id = 0; id < kadoka::physics::kV0MaxBodies; ++id) {
        crowded.add_body(make_sphere(id, Vec3{static_cast<double>(id), 1.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    }
    check(throws_invalid([&] { crowded.add_body(make_sphere(9999, Vec3{0.0, 1.0, 5.0}, 0.5, 1.0, 0.0, 0.0)); }),
          "拒否: 剛体数が kV0MaxBodies を超える");
}

/* { "責務": "同じ条件と同じ初期状態から同じ結果になること（replay）を確認する", "処理": ["登録順を変えた2つの世界を同じ step 数だけ進め、state_hash と snapshot が一致することを確認する", "step を分けて進めても、一度に進めた場合と一致することを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_deterministic_replay() {
    const PhysicsWorldConfig config = make_config(-9.8, 240);
    std::vector<PhysicsBodyDesc> bodies;
    for (std::uint32_t id = 1; id <= 8; ++id) {
        bodies.push_back(make_sphere(id, Vec3{static_cast<double>(id), 2.0 + 0.3 * id, 0.0}, 0.4, 1.0, 0.3, 0.6));
    }

    ReferencePhysicsWorld forward(config);
    for (const PhysicsBodyDesc& body : bodies) {
        forward.add_body(body);
    }
    ReferencePhysicsWorld reversed(config);
    for (auto it = bodies.rbegin(); it != bodies.rend(); ++it) {
        reversed.add_body(*it);
    }
    forward.apply_force(3, Vec3{0.5, 0.0, -0.5});
    reversed.apply_force(3, Vec3{0.5, 0.0, -0.5});
    forward.step(240);
    reversed.step(240);
    check(forward.state_hash() == reversed.state_hash(), "replay: 登録順に依らず同じ state_hash");

    const PhysicsSnapshot a = forward.snapshot();
    const PhysicsSnapshot b = reversed.snapshot();
    bool same = a.bodies.size() == b.bodies.size();
    for (std::size_t i = 0; same && i < a.bodies.size(); ++i) {
        const BodySnapshot& x = a.bodies[i];
        const BodySnapshot& y = b.bodies[i];
        same = x.id == y.id && x.position.x == y.position.x && x.position.y == y.position.y &&
               x.position.z == y.position.z && x.linear_velocity.x == y.linear_velocity.x &&
               x.linear_velocity.y == y.linear_velocity.y && x.linear_velocity.z == y.linear_velocity.z;
    }
    check(same, "replay: snapshot の値がビット単位で一致する");

    ReferencePhysicsWorld split(config);
    for (const PhysicsBodyDesc& body : bodies) {
        split.add_body(body);
    }
    split.apply_force(3, Vec3{0.5, 0.0, -0.5});
    split.step(100);
    split.step(140);
    check(split.state_hash() == forward.state_hash(), "replay: step を分けても同じ state_hash");
}

/* { "責務": "状態ハッシュが状態の違いに反応することを確認する", "処理": ["step で状態が変わると値が変わる", "未適用の力の有無で値が変わる", "snapshot が id 昇順に並ぶ"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_hash_sensitivity_and_order() {
    ReferencePhysicsWorld world(make_config(-9.8, 10));
    world.add_body(make_sphere(5, Vec3{0.0, 3.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    world.add_body(make_sphere(2, Vec3{1.0, 3.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    const std::uint64_t before = world.state_hash();
    world.step(1);
    check(world.state_hash() != before, "hash: step で値が変わる");

    ReferencePhysicsWorld plain(make_config(-9.8, 10));
    plain.add_body(make_sphere(1, Vec3{0.0, 3.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    ReferencePhysicsWorld pending(make_config(-9.8, 10));
    pending.add_body(make_sphere(1, Vec3{0.0, 3.0, 0.0}, 0.5, 1.0, 0.0, 0.0));
    pending.apply_force(1, Vec3{1.0, 0.0, 0.0});
    check(plain.state_hash() != pending.state_hash(), "hash: 未適用の力で値が変わる");

    const PhysicsSnapshot snap = world.snapshot();
    check(snap.bodies.size() == 2 && snap.bodies[0].id == 2 && snap.bodies[1].id == 5, "snapshot: id の昇順に並ぶ");
    check(snap.completed_steps == 1, "snapshot: 完了 step 数を含む");
}

/* { "責務": "軌跡が 1 step ごとの snapshot を含み、1 回の step(N) と最終状態が一致することを確認する", "処理": ["フレーム数が step 数 + 1 になる", "各フレームの completed_steps が 0 から順に増える", "最終フレームが step(N) の結果と同じ", "step 数 0 の要求を拒否する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_trajectory_frames() {
    const std::uint32_t steps = 30;
    ReferencePhysicsWorld stepped(make_config(-9.8, steps));
    stepped.add_body(make_sphere(1, Vec3{0.0, 2.0, 0.0}, 0.5, 1.0, 0.3, 0.2));
    ReferencePhysicsWorld whole(make_config(-9.8, steps));
    whole.add_body(make_sphere(1, Vec3{0.0, 2.0, 0.0}, 0.5, 1.0, 0.3, 0.2));

    const kadoka::physics::PhysicsTrajectory trajectory = kadoka::physics::record_trajectory(stepped, steps);
    check(trajectory.frames.size() == steps + 1, "trajectory: フレーム数は step 数 + 1");
    bool counts_ok = true;
    for (std::size_t k = 0; k < trajectory.frames.size(); ++k) {
        if (trajectory.frames[k].completed_steps != k) {
            counts_ok = false;
        }
    }
    check(counts_ok, "trajectory: 各フレームの completed_steps が 0 から順に増える");

    whole.step(steps);
    const PhysicsSnapshot last = trajectory.frames.back();
    const PhysicsSnapshot expected = whole.snapshot();
    check(last.bodies.size() == 1 && expected.bodies.size() == 1 &&
              last.bodies[0].position.y == expected.bodies[0].position.y &&
              last.bodies[0].linear_velocity.y == expected.bodies[0].linear_velocity.y,
          "trajectory: 最終フレームは step(N) と同じ状態");

    bool rejected = false;
    try {
        kadoka::physics::record_trajectory(stepped, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "trajectory: step 数 0 の要求を拒否する");
}

} // namespace

/* { "責務": "参照実装の試験を全て実行し、失敗があれば非0で終了する", "処理": ["各試験を順に呼ぶ", "失敗件数に応じた終了コードを返す"], "引数": {}, "戻り値": { "exit_code": "0 なら全て成功" }, "副作用": { "標準出力": "失敗した検査名を出す" }, "エラー": {}, "補足": [] } */
int main() {
    test_free_fall_closed_form();
    test_floor_contact();
    test_restitution_and_friction();
    test_impulse_and_force();
    test_rejections();
    test_deterministic_replay();
    test_hash_sensitivity_and_order();
    test_trajectory_frames();
    if (failures != 0) {
        std::cout << failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "physics reference world tests passed\n";
    return 0;
}
