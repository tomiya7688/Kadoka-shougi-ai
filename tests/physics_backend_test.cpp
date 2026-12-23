#include "kadoka/physics_backend/physics_world.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::physics_backend::BodyDesc;
using kadoka::physics_backend::BodyMode;
using kadoka::physics_backend::detect_sphere_plane;
using kadoka::physics_backend::detect_sphere_sphere;
using kadoka::physics_backend::FloorDesc;
using kadoka::physics_backend::IPhysicsWorld;
using kadoka::physics_backend::PhysicsSnapshot;
using kadoka::physics_backend::PureFixedStepWorld;
using kadoka::physics_backend::snapshot_hash;
using kadoka::physics_backend::Vec3;
using kadoka::physics_backend::WorldConfig;

// {
//   責務: [require: 条件が偽なら失敗理由を例外として報告する],
//   処理: [1: 条件が偽なら runtime_error を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの値が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較値] [rhs: 比較値] [tolerance: 許容誤差],
//   戻り値: [same: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs, const double tolerance = 1e-9) {
    return std::abs(lhs - rhs) <= tolerance;
}

// {
//   責務: [expect_invalid: 処理が invalid_argument を送出することを確かめる],
//   処理: [1: 処理を実行する] [2: invalid_argument なら成功とする] [3: 送出されなければ失敗とする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [送出されない、または別の例外なら runtime_error]
// }
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_ball: 静的でない球の記述子を作る],
//   処理: [1: ID・位置・質量・半径を設定する],
//   引数: [id: 剛体ID] [position: 初期位置] [radius: 半径],
//   戻り値: [desc: 球の記述子],
//   副作用: [なし],
//   エラー: [なし]
// }
BodyDesc make_ball(const std::uint32_t id, const Vec3& position, const double radius = 0.5) {
    BodyDesc desc;
    desc.id = id;
    desc.position = position;
    desc.mass = 2.0;
    desc.radius = radius;
    desc.mode = BodyMode::kDynamic;
    return desc;
}

// {
//   責務: [test_sphere_sphere_detection: 球同士の接触判定の有無・めり込み量・法線を確かめる],
//   処理: [1: 離れた球が非接触か確かめる] [2: 重なった球のめり込み量と法線を確かめる] [3: 中心一致時の法線を確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_sphere_sphere_detection() {
    const auto apart = detect_sphere_sphere(Vec3{0, 0, 0}, 0.5, Vec3{2, 0, 0}, 0.5);
    require(!apart.touching, "separated spheres must not touch");

    const auto overlap = detect_sphere_sphere(Vec3{0, 0, 0}, 0.5, Vec3{0.8, 0, 0}, 0.5);
    require(overlap.touching, "overlapping spheres must touch");
    require(near(overlap.depth, 0.2), "depth must be reach minus distance");
    require(near(overlap.normal.x, 1.0) && near(overlap.normal.y, 0.0) && near(overlap.normal.z, 0.0),
            "normal must point from A to B");

    const auto coincident = detect_sphere_sphere(Vec3{1, 1, 1}, 0.5, Vec3{1, 1, 1}, 0.5);
    require(coincident.touching && near(coincident.normal.x, 1.0), "coincident centers use +x normal");

    expect_invalid([] { detect_sphere_sphere(Vec3{}, 0.0, Vec3{}, 0.5); }, "zero radius must be rejected");
}

// {
//   責務: [test_sphere_plane_detection: 球と平面の接触判定を確かめる],
//   処理: [1: 平面の上の球が非接触か確かめる] [2: 平面に沈んだ球のめり込み量と法線を確かめる] [3: 法線が単位長でない入力を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_sphere_plane_detection() {
    const Vec3 up{0, 1, 0};
    const auto above = detect_sphere_plane(Vec3{0, 1.0, 0}, 0.5, up, 0.0);
    require(!above.touching, "sphere above the plane must not touch");

    const auto sunk = detect_sphere_plane(Vec3{0, 0.3, 0}, 0.5, up, 0.0);
    require(sunk.touching && near(sunk.depth, 0.2), "depth must be radius minus signed distance");
    require(near(sunk.normal.y, 1.0), "normal must be the plane normal");

    expect_invalid([&] { detect_sphere_plane(Vec3{}, 0.5, Vec3{0, 2, 0}, 0.0); }, "non-unit normal must be rejected");
}

// {
//   責務: [test_free_fall_matches_closed_form: 重力だけの自由落下が半陰的オイラーの閉形式と一致することを確かめる],
//   処理: [1: 床なしの世界で60ステップ進める] [2: 速度と位置を閉形式と比べる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_free_fall_matches_closed_form() {
    WorldConfig config;
    config.gravity = Vec3{0, -9.81, 0};
    config.fixed_dt = 1.0 / 60.0;
    PureFixedStepWorld world(config);
    world.add_body(make_ball(1, Vec3{0, 10.0, 0}));

    const std::uint64_t steps = 60;
    world.run(steps);
    const auto snap = world.snapshot();
    require(snap.step_count == steps, "step count must match run count");
    const double dt = config.fixed_dt;
    const double n = static_cast<double>(steps);
    // 半陰的オイラー: 速度を先に更新し、更新後の速度で位置を進める。
    const double expected_vy = -9.81 * n * dt;
    const double expected_y = 10.0 - 9.81 * dt * dt * n * (n + 1.0) / 2.0;
    require(near(snap.bodies[0].linear_velocity.y, expected_vy), "free fall velocity must match closed form");
    require(near(snap.bodies[0].position.y, expected_y), "free fall position must match closed form");
    require(near(snap.time, n * dt), "time must advance by fixed_dt per step");
}

// {
//   責務: [test_force_and_impulse: 力は次のstepだけ作用し、衝撃量は即時に速度へ加わることを確かめる],
//   処理: [1: 重力0の世界で力を加えて1ステップ進める] [2: 速度増分が F/m * dt になるか確かめる] [3: 次のstepでは力が残らないことを確かめる] [4: 衝撃量が即時に速度へ加わるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_force_and_impulse() {
    WorldConfig config;
    config.gravity = Vec3{};
    config.fixed_dt = 1.0 / 60.0;
    PureFixedStepWorld world(config);
    world.add_body(make_ball(7, Vec3{}));

    world.apply_force(7, Vec3{4, 0, 0});
    world.step();
    require(near(world.snapshot().bodies[0].linear_velocity.x, 2.0 / 60.0), "force must add F/m*dt");
    world.step();
    require(near(world.snapshot().bodies[0].linear_velocity.x, 2.0 / 60.0), "force must be cleared after step");

    world.apply_impulse(7, Vec3{0, 6, 0});
    require(near(world.snapshot().bodies[0].linear_velocity.y, 3.0), "impulse must change velocity by J/m");
}

// {
//   責務: [test_static_body_rules: 静的剛体が動かず、力や衝撃量を受け付けないことを確かめる],
//   処理: [1: 静的剛体を追加する] [2: 力・衝撃量を拒否するか確かめる] [3: 重力下でも位置が変わらないか確かめる] [4: 速度付きの静的剛体を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_static_body_rules() {
    WorldConfig config;
    PureFixedStepWorld world(config);
    BodyDesc floor_ball = make_ball(3, Vec3{0, 0, 0});
    floor_ball.mode = BodyMode::kStatic;
    world.add_body(floor_ball);

    expect_invalid([&] { world.apply_force(3, Vec3{1, 0, 0}); }, "static body must reject force");
    expect_invalid([&] { world.apply_impulse(3, Vec3{1, 0, 0}); }, "static body must reject impulse");
    world.run(10);
    require(near(world.snapshot().bodies[0].position.x, 0.0) && near(world.snapshot().bodies[0].position.y, 0.0),
            "static body must not move");

    BodyDesc moving = floor_ball;
    moving.id = 4;
    moving.linear_velocity = Vec3{1, 0, 0};
    expect_invalid([&] { world.add_body(moving); }, "static body with velocity must be rejected");
}

// {
//   責務: [test_sphere_bounce_with_floor: 床での反発が反発係数どおりに速度を反転させ、めり込みを残さないことを確かめる],
//   処理: [1: 床に少しめり込み下向きに速度を持つ球を置く] [2: 1ステップ進める] [3: 法線速度が -e 倍になるか確かめる] [4: 位置が床の上に押し戻されるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_sphere_bounce_with_floor() {
    WorldConfig config;
    config.gravity = Vec3{};
    config.floor = FloorDesc{Vec3{0, 1, 0}, 0.0, 0.5};
    PureFixedStepWorld world(config);
    BodyDesc ball = make_ball(1, Vec3{0, 0.5 - 0.01, 0});
    ball.restitution = 1.0;
    ball.linear_velocity = Vec3{0, -2.0, 0};
    world.add_body(ball);

    world.step();
    const auto after = world.snapshot().bodies[0];
    // 床の反発係数 0.5 と球の 1.0 の小さい方を採用する。法線速度 -2 は (1 + 0.5) * 2 だけ押し戻され +1 になる。
    require(near(after.linear_velocity.y, 1.0), "bounce velocity must follow the smaller restitution");
    require(near(after.position.y, 0.5), "sphere must be pushed back onto the floor");
}

// {
//   責務: [test_head_on_equal_mass_swaps_velocities: 等質量の正面衝突が反発係数1で速度を入れ替えることを確かめる],
//   処理: [1: 重力0で2球を向かい合わせる] [2: 30ステップ進める] [3: 速度が入れ替わったか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_head_on_equal_mass_swaps_velocities() {
    WorldConfig config;
    config.gravity = Vec3{};
    PureFixedStepWorld world(config);
    BodyDesc a = make_ball(1, Vec3{0, 0, 0});
    a.linear_velocity = Vec3{1, 0, 0};
    a.restitution = 1.0;
    BodyDesc b = make_ball(2, Vec3{1.5, 0, 0});
    b.linear_velocity = Vec3{-1, 0, 0};
    b.restitution = 1.0;
    world.add_body(a);
    world.add_body(b);
    world.run(30);
    const auto snap = world.snapshot();
    require(near(snap.bodies[0].linear_velocity.x, -1.0) && near(snap.bodies[1].linear_velocity.x, 1.0),
            "equal-mass elastic collision must swap velocities");
}

// {
//   責務: [test_orientation_stays_unit: 角速度で回した向きが単位四元数のまま、回転方向に進むことを確かめる],
//   処理: [1: z軸まわりに角速度を与え1秒進める] [2: ノルムが1か確かめる] [3: z成分が正の方向に回っているか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_orientation_stays_unit() {
    WorldConfig config;
    config.gravity = Vec3{};
    PureFixedStepWorld world(config);
    BodyDesc spin = make_ball(9, Vec3{});
    spin.angular_velocity = Vec3{0, 0, 1.5707963267948966};
    world.add_body(spin);
    world.run(60);
    const auto q = world.snapshot().bodies[0].orientation;
    const double norm = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    require(near(norm, 1.0, 1e-12), "orientation must remain a unit quaternion");
    // 90度の回転なので z 成分は約 sin(45度)。数値積分の誤差を許容する。
    require(near(q.z, std::sin(0.7853981633974483), 1e-2) && q.z > 0.0, "spin must follow the angular velocity");
}

// {
//   責務: [test_determinism_and_hash: 同じ入力で同じハッシュになり、入力が違えば変わることを確かめる],
//   処理: [1: 同じ世界を2回作って進める] [2: ハッシュが一致するか確かめる] [3: 初速を変えるとハッシュが変わるか確かめる] [4: -0 と +0 が同じハッシュになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_determinism_and_hash() {
    auto run_world = [](const double vx) {
        WorldConfig config;
        config.floor = FloorDesc{Vec3{0, 1, 0}, 0.0, 0.3};
        PureFixedStepWorld world(config);
        BodyDesc ball = make_ball(1, Vec3{0, 2.0, 0});
        ball.linear_velocity = Vec3{vx, 0, 0};
        ball.angular_velocity = Vec3{0.1, 0.2, 0.3};
        world.add_body(ball);
        world.add_body(make_ball(2, Vec3{0.8, 3.0, 0}));
        world.run(120);
        return snapshot_hash(world.snapshot());
    };
    require(run_world(0.5) == run_world(0.5), "same input must give the same hash");
    require(run_world(0.5) != run_world(0.6), "different input must change the hash");

    PhysicsSnapshot plus;
    PhysicsSnapshot minus;
    plus.bodies.push_back({1, BodyMode::kDynamic, Vec3{0.0, 0.0, 0.0}, {}, Vec3{}, Vec3{}});
    minus.bodies.push_back({1, BodyMode::kDynamic, Vec3{-0.0, 0.0, 0.0}, {}, Vec3{}, Vec3{}});
    require(snapshot_hash(plus) == snapshot_hash(minus), "-0 must hash as +0");
}

// {
//   責務: [test_ordering_and_budget_and_validation: 剛体の並びと予算・不正入力の拒否を確かめる],
//   処理: [1: 逆順で追加してもID昇順になるか確かめる] [2: 重複IDを拒否するか確かめる] [3: 剛体数の予算を超えると拒否するか確かめる] [4: steps の予算を超えると拒否するか確かめる] [5: 不正な固定時間刻みを拒否するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_ordering_and_budget_and_validation() {
    WorldConfig config;
    PureFixedStepWorld world(config);
    world.add_body(make_ball(30, Vec3{}));
    world.add_body(make_ball(10, Vec3{}));
    world.add_body(make_ball(20, Vec3{}));
    const auto snap = world.snapshot();
    require(snap.bodies.size() == 3 && snap.bodies[0].id == 10 && snap.bodies[1].id == 20 && snap.bodies[2].id == 30,
            "snapshot must be ordered by id");

    expect_invalid([&] { world.add_body(make_ball(20, Vec3{})); }, "duplicate id must be rejected");

    PureFixedStepWorld full(config);
    for (std::uint32_t id = 1; id <= IPhysicsWorld::kMaxBodies; ++id)
        full.add_body(make_ball(id, Vec3{}));
    expect_invalid([&] { full.add_body(make_ball(999, Vec3{})); }, "body budget must be enforced");

    expect_invalid([&] { world.run(IPhysicsWorld::kMaxSteps + 1); }, "step budget must be enforced");
    world.run(IPhysicsWorld::kMaxSteps);
    require(world.snapshot().step_count == IPhysicsWorld::kMaxSteps, "run must advance the step budget");

    WorldConfig bad;
    bad.fixed_dt = 0.0;
    expect_invalid([&] { PureFixedStepWorld broken(bad); }, "non-positive fixed_dt must be rejected");
    expect_invalid([&] { world.apply_force(999, Vec3{}); }, "unknown id must be rejected");
}

} // namespace

// {
//   責務: [main: 物理契約と参照実装の各テストを実行し、失敗があれば非0で終わる],
//   処理: [1: 各テストを順に実行する] [2: 失敗した項目を標準エラーへ出す] [3: 全件成功なら0を返す],
//   引数: [なし],
//   戻り値: [exit_code: 全件成功なら0、失敗があれば1],
//   副作用: [標準出力と標準エラーへ結果を書く],
//   エラー: [テストの失敗は1として報告する]
// }
int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"sphere_sphere_detection", test_sphere_sphere_detection},
        {"sphere_plane_detection", test_sphere_plane_detection},
        {"free_fall_matches_closed_form", test_free_fall_matches_closed_form},
        {"force_and_impulse", test_force_and_impulse},
        {"static_body_rules", test_static_body_rules},
        {"sphere_bounce_with_floor", test_sphere_bounce_with_floor},
        {"head_on_equal_mass_swaps_velocities", test_head_on_equal_mass_swaps_velocities},
        {"orientation_stays_unit", test_orientation_stays_unit},
        {"determinism_and_hash", test_determinism_and_hash},
        {"ordering_and_budget_and_validation", test_ordering_and_budget_and_validation},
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
