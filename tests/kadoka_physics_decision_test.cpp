#include "kadoka/physics/physics_decision.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::physics::PhysicsBudget;
using kadoka::physics::PhysicsDecisionBackend;
using kadoka::physics::PhysicsObservation;
using kadoka::physics::PhysicsTarget;
using kadoka::physics::PhysicsWorldSpec;
using kadoka::physics::PointMassBackend;
using kadoka::physics::PointMassWorld;

/* {
  "責務": { "require": "条件が偽なら失敗理由付きの例外を送出する（Release でも検査する）" },
  "処理": ["条件が偽なら runtime_error を送出する"],
  "引数": {
    "condition": "期待する条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "make_spec": "検査で共通に使う4つの穴と16個の物体の世界を作る" },
  "処理": [
    "幅と高さを1にした世界を作る",
    "四隅寄りに4つの穴を置く",
    "物体の数と物理量を既定に近い値にする"
  ],
  "引数": {},
  "戻り値": { "spec": "共通の世界の定義" }
} */
PhysicsWorldSpec make_spec() {
    PhysicsWorldSpec spec;
    spec.targets = {
        PhysicsTarget{10, 0.1, 0.1, 0.05},
        PhysicsTarget{11, 0.9, 0.1, 0.05},
        PhysicsTarget{12, 0.1, 0.9, 0.05},
        PhysicsTarget{13, 0.9, 0.9, 0.05},
    };
    spec.body_count = 16;
    return spec;
}

/* {
  "責務": { "make_budget": "検査で共通に使う上限（seed は呼び出し側で設定する）を作る" },
  "処理": ["既定の上限を返す"],
  "引数": {},
  "戻り値": { "budget": "共通の上限" }
} */
PhysicsBudget make_budget() {
    PhysicsBudget budget;
    budget.max_steps = 2000;
    return budget;
}

/* {
  "責務": { "same_observation": "2つの結果が全項目で一致するかを返す" },
  "処理": [
    "配列の長さと各要素を比べる（無限大同士は一致とみなす）",
    "ステップ数・経過時間・状態ハッシュを比べる"
  ],
  "引数": {
    "a": "比較する結果",
    "b": "比較する結果"
  },
  "戻り値": { "same": "全項目が一致すれば true" }
} */
bool same_observation(const PhysicsObservation& a, const PhysicsObservation& b) {
    return a.move_mass == b.move_mass && a.arrival_time == b.arrival_time &&
           a.collision_impulse == b.collision_impulse && a.occupancy == b.occupancy && a.steps == b.steps &&
           a.elapsed_time == b.elapsed_time && a.state_hash == b.state_hash;
}

/* {
  "責務": { "expect_invalid": "関数が invalid_argument を送出することを確かめる" },
  "処理": ["関数を呼び、invalid_argument が出なければ失敗とする"],
  "引数": {
    "action": "検査する処理",
    "name": "検査名"
  },
  "戻り値": {},
  "エラー": { "std::runtime_error": "例外が出ない、または別の型の例外が出た" }
} */
template <typename Action> void expect_invalid(Action action, const std::string& name) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(name + ": invalid_argument が送出されませんでした");
}

/* {
  "責務": { "test_spec_validation": "不正な世界の定義が拒否されることを検査する" },
  "処理": [
    "幅が0の定義を拒否する",
    "穴が0件の定義を拒否する",
    "move_id が重複する定義を拒否する",
    "穴が世界の外にある定義を拒否する",
    "反発係数が範囲外の定義を拒否する",
    "物体数が0の定義を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "期待した拒否が行われなかった" }
} */
void test_spec_validation() {
    PointMassWorld world;
    PhysicsWorldSpec spec = make_spec();
    spec.width = 0.0;
    expect_invalid([&] { world.reset(spec, 1); }, "幅0");

    spec = make_spec();
    spec.targets.clear();
    expect_invalid([&] { world.reset(spec, 1); }, "穴0件");

    spec = make_spec();
    spec.targets[1].move_id = spec.targets[0].move_id;
    expect_invalid([&] { world.reset(spec, 1); }, "move_id重複");

    spec = make_spec();
    spec.targets[0].x = 1.5;
    expect_invalid([&] { world.reset(spec, 1); }, "穴が世界の外");

    spec = make_spec();
    spec.restitution = 1.5;
    expect_invalid([&] { world.reset(spec, 1); }, "反発係数の範囲外");

    spec = make_spec();
    spec.body_count = 0;
    expect_invalid([&] { world.reset(spec, 1); }, "物体0");
}

/* {
  "責務": { "test_budget_and_state_checks": "上限の検査と run の前提（reset 済み・seed 一致）を検査する" },
  "処理": [
    "reset 前の run を logic_error で拒否する",
    "max_steps が0の上限を拒否する",
    "fixed_dt が0の上限を拒否する",
    "物体数が max_bodies を超える上限を拒否する",
    "reset と異なる seed の上限を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "期待した拒否が行われなかった" }
} */
void test_budget_and_state_checks() {
    PointMassBackend backend;
    PhysicsBudget budget = make_budget();
    // reset 前の run は前提違いのため logic_error で拒否する
    try {
        (void)backend.run(budget);
        throw std::runtime_error("reset前のrun: logic_error が送出されませんでした");
    } catch (const std::logic_error&) {
    }

    backend.reset(make_spec(), 7);
    budget.seed = 7;

    PhysicsBudget zero_steps = budget;
    zero_steps.max_steps = 0;
    expect_invalid([&] { (void)backend.run(zero_steps); }, "max_steps0");

    PhysicsBudget zero_dt = budget;
    zero_dt.fixed_dt = 0.0;
    expect_invalid([&] { (void)backend.run(zero_dt); }, "fixed_dt0");

    PhysicsBudget small_limit = budget;
    small_limit.max_bodies = 8;
    expect_invalid([&] { (void)backend.run(small_limit); }, "max_bodies超過");

    PhysicsBudget other_seed = budget;
    other_seed.seed = 8;
    expect_invalid([&] { (void)backend.run(other_seed); }, "seed不一致");
}

/* {
  "責務": { "test_replay_determinism": "同じ入力の再実行が一致し、seed を変えると状態が変わることを検査する" },
  "処理": [
    "同じ定義と seed で2回実行し、全項目が一致することを確かめる",
    "seed だけを変えた実行で状態ハッシュが変わることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "再現性が無い、または seed に依存しない" }
} */
void test_replay_determinism() {
    PhysicsBudget budget = make_budget();

    PointMassBackend first;
    first.reset(make_spec(), 42);
    budget.seed = 42;
    const PhysicsObservation a = first.run(budget);

    PointMassBackend second;
    second.reset(make_spec(), 42);
    const PhysicsObservation b = second.run(budget);
    require(same_observation(a, b), "同じ seed の再実行が一致しません");

    PointMassBackend other;
    other.reset(make_spec(), 43);
    budget.seed = 43;
    const PhysicsObservation c = other.run(budget);
    require(a.state_hash != c.state_hash, "seed を変えても状態ハッシュが変わりません");
}

/* {
  "責務": { "test_reset_reuse": "同じ backend を reset し直しても、reset 直後の状態から同じ結果になることを検査する" },
  "処理": [
    "seed 1 で実行して結果を得る",
    "別の seed で実行して結果を変える",
    "seed 1 へ reset し直して実行し、最初の結果と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "reset 直後の状態から始まらない" }
} */
void test_reset_reuse() {
    PhysicsBudget budget = make_budget();

    PointMassBackend backend;
    backend.reset(make_spec(), 1);
    budget.seed = 1;
    const PhysicsObservation first = backend.run(budget);

    backend.reset(make_spec(), 2);
    budget.seed = 2;
    (void)backend.run(budget);

    backend.reset(make_spec(), 1);
    budget.seed = 1;
    const PhysicsObservation again = backend.run(budget);
    require(same_observation(first, again), "reset し直した後の結果が最初の実行と一致しません");
}

/* {
  "責務": { "test_capture_and_early_stop": "全物体が捕獲された時点で止まり、集計が保存則を満たすことを検査する" },
  "処理": [
    "既定に近い定義で上限内に全捕獲されることを確かめる",
    "ステップ数が上限より少ないことを確かめる",
    "捕獲数と質量の合計が物体数と一致することを確かめる",
    "捕獲された穴だけ有限の到達時刻を持つことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "捕獲・早期終了・集計の条件が満たされない" }
} */
void test_capture_and_early_stop() {
    PhysicsBudget budget = make_budget();
    PhysicsWorldSpec spec = make_spec();
    PointMassBackend backend;
    backend.reset(spec, 5);
    budget.seed = 5;
    const PhysicsObservation result = backend.run(budget);

    std::uint64_t captured = 0;
    double mass = 0.0;
    for (std::size_t k = 0; k < result.occupancy.size(); ++k) {
        captured += result.occupancy[k];
        mass += result.move_mass[k];
        const bool reached = result.occupancy[k] > 0;
        require(reached == std::isfinite(result.arrival_time[k]), "到達時刻と捕獲数が対応しません");
        if (reached)
            require(result.arrival_time[k] <= result.elapsed_time, "到達時刻が実行時間を超えています");
    }
    require(captured == spec.body_count, "全物体が捕獲されていません");
    require(std::abs(mass - spec.body_count * spec.body_mass) < 1e-12, "捕獲質量の合計が一致しません");
    require(result.steps < budget.max_steps, "全捕獲後も停止していません");
    require(result.elapsed_time == static_cast<double>(result.steps) * budget.fixed_dt,
            "経過時間がステップ数と時間刻みの積と一致しません");
}

/* {
  "責務": { "test_step_cap": "max_steps が上限として働き、経過時間が時間刻みと一致することを検査する" },
  "処理": [
    "捕獲が終わらない短い上限で実行する",
    "ステップ数が上限と一致することを確かめる",
    "経過時間が上限ステップ数と時間刻みの積と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "上限を超えて進んだ、または経過時間が合わない" }
} */
void test_step_cap() {
    PhysicsBudget budget = make_budget();
    budget.max_steps = 3;
    budget.seed = 9;
    PointMassBackend backend;
    backend.reset(make_spec(), 9);
    const PhysicsObservation result = backend.run(budget);
    require(result.steps == 3, "max_steps で止まっていません");
    require(result.elapsed_time == 3.0 * budget.fixed_dt, "経過時間が一致しません");
}

/* {
  "責務": { "test_walls_and_energy": "壁と衝突が反発係数1のとき運動エネルギーを保存し、物体が世界の外へ出ないことを検査する" },
  "処理": [
    "引力と減衰を0にし、反発係数を1にする",
    "捕獲されない位置の穴を置き、物体が捕獲されないことを確かめる",
    "実行前後の運動エネルギーが一致することを確かめる",
    "衝突インパルスが実際に発生したことを確かめる",
    "全ステップで物体が世界の内側にあることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "エネルギーが保存されない、衝突が起きない、または世界の外へ出た" }
} */
void test_walls_and_energy() {
    PhysicsWorldSpec spec;
    spec.body_count = 20;
    spec.body_radius = 0.05;
    spec.pull_acceleration = 0.0;
    spec.drag = 0.0;
    spec.restitution = 1.0;
    spec.initial_speed = 0.5;
    // 捕獲されないよう、半径の極小な穴を角に置く
    spec.targets = {PhysicsTarget{1, 0.0, 0.0, 1e-9}};

    PointMassWorld world;
    world.reset(spec, 11);
    const auto kinetic_energy = [&] {
        double total = 0.0;
        for (const auto& body : world.bodies())
            total += 0.5 * spec.body_mass * (body.vx * body.vx + body.vy * body.vy);
        return total;
    };
    const double before = kinetic_energy();

    const double dt = 1.0 / 60.0;
    for (int s = 0; s < 600; ++s) {
        world.step(dt);
        for (const auto& body : world.bodies()) {
            require(body.x >= 0.0 && body.x <= spec.width, "物体のx座標が世界の外です");
            require(body.y >= 0.0 && body.y <= spec.height, "物体のy座標が世界の外です");
        }
    }

    const PhysicsObservation result = world.observation();
    std::uint64_t captured = 0;
    for (const std::uint32_t count : result.occupancy)
        captured += count;
    require(captured == 0, "検査用の穴で物体が捕獲されました");

    double impulse = 0.0;
    for (const auto& body : world.bodies())
        impulse += body.impulse;
    require(impulse > 0.0, "物体同士の衝突が一度も起きていません");

    const double after = kinetic_energy();
    require(std::abs(after - before) <= 1e-9 * before, "運動エネルギーが保存されません");
}

} // namespace

int main() {
    try {
        test_spec_validation();
        test_budget_and_state_checks();
        test_replay_determinism();
        test_reset_reuse();
        test_capture_and_early_stop();
        test_step_cap();
        test_walls_and_energy();
    } catch (const std::exception& error) {
        std::cerr << "physics_decision_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "physics_decision_test passed\n";
    return 0;
}
