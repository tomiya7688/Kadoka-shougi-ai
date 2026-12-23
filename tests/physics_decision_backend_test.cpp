#include "kadoka/physics_decision/toy_ball_backend.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::physics_decision::PhysicsBudget;
using kadoka::physics_decision::PhysicsObservation;
using kadoka::physics_decision::PhysicsTarget;
using kadoka::physics_decision::PhysicsWorldSpec;
using kadoka::physics_decision::ToyBallBackend;

int failures = 0;

/* {"責務": "expect: 条件が偽なら失敗として数える", "引数": {"condition": "検査する条件", "message": "失敗時に表示する名前"}, "戻り値": "なし"} */
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

/* {"責務": "expect_throws: 関数が std::invalid_argument を投げることを検査する", "引数": {"message": "失敗時に表示する名前", "action": "実行する処理"}, "戻り値": "なし"} */
template <typename Action> void expect_throws(const std::string& message, Action action) {
    try {
        action();
        expect(false, message + "（例外が出なかった）");
    } catch (const std::invalid_argument&) {
    }
}

/* {"責務": "make_spec: 検査用の標準の世界を作る", "戻り値": "PhysicsWorldSpec（幅10・高さ10・重力9.8・穴3つ・body 16）"} */
PhysicsWorldSpec make_spec() {
    PhysicsWorldSpec spec;
    spec.width = 10.0;
    spec.height = 10.0;
    spec.gravity = 9.8;
    spec.restitution = 0.5;
    spec.body_count = 16;
    spec.targets = {
        PhysicsTarget{0, 2.0, 10.0, 0.8},
        PhysicsTarget{1, 5.0, 10.0, 0.8},
        PhysicsTarget{2, 8.0, 10.0, 0.8},
    };
    return spec;
}

/* {"責務": "make_budget: 検査用の標準の上限を作る", "引数": {"seed": "seed"}, "戻り値": "PhysicsBudget（2000ステップ・dt 0.01・body 上限32）"} */
PhysicsBudget make_budget(std::uint64_t seed) {
    PhysicsBudget budget;
    budget.max_steps = 2000;
    budget.fixed_dt = 0.01;
    budget.max_bodies = 32;
    budget.seed = seed;
    return budget;
}

/* {"責務": "run_once: 新しい backend で reset と run を1回行う", "引数": {"spec": "世界", "seed": "seed", "budget": "上限"}, "戻り値": "観測"} */
PhysicsObservation run_once(const PhysicsWorldSpec& spec, std::uint64_t seed, const PhysicsBudget& budget) {
    ToyBallBackend backend;
    backend.reset(spec, seed);
    return backend.run(budget);
}

/* {"責務": "sum: 観測値の合計を返す", "引数": {"values": "合計する値"}, "戻り値": "合計"} */
double sum(const std::vector<double>& values) {
    double total = 0.0;
    for (double value : values) {
        total += value;
    }
    return total;
}

/* {"責務": "test_replay_is_deterministic: 同じ spec・seed・budget は同じ観測と hash を返す", "引数": "なし", "戻り値": "なし"} */
void test_replay_is_deterministic() {
    const PhysicsWorldSpec spec = make_spec();
    const PhysicsBudget budget = make_budget(7);
    const PhysicsObservation first = run_once(spec, 7, budget);
    const PhysicsObservation second = run_once(spec, 7, budget);
    expect(first.replay_hash == second.replay_hash, "同じ入力の replay_hash が一致する");
    expect(first.occupancy == second.occupancy, "同じ入力の occupancy が一致する");
    expect(first.arrival_time == second.arrival_time, "同じ入力の arrival_time が一致する");
    expect(first.steps == second.steps, "同じ入力の steps が一致する");
    expect(sum(first.occupancy) > 0.0, "標準の世界では穴に入る body が1つ以上ある");
}

/* {"責務": "test_seed_sensitivity: seed が違えば初期配置が違い、hash も変わる", "引数": "なし", "戻り値": "なし"} */
void test_seed_sensitivity() {
    const PhysicsWorldSpec spec = make_spec();
    const PhysicsObservation a = run_once(spec, 1, make_budget(1));
    const PhysicsObservation b = run_once(spec, 2, make_budget(2));
    expect(a.replay_hash != b.replay_hash, "seed が違えば replay_hash が変わる");
}

/* {"責務": "test_reset_reuse_matches_fresh_run: 同じ backend で run を繰り返しても、reset 後の初回と同じ観測になる", "引数": "なし", "戻り値": "なし"} */
void test_reset_reuse_matches_fresh_run() {
    const PhysicsWorldSpec spec = make_spec();
    const PhysicsBudget budget = make_budget(11);
    ToyBallBackend backend;
    backend.reset(spec, 11);
    const PhysicsObservation first = backend.run(budget);
    const PhysicsObservation again = backend.run(budget);
    expect(first.replay_hash == again.replay_hash, "同じ backend での再 run が初回と一致する");

    const std::size_t capacity_before = backend.body_capacity();
    backend.reset(spec, 11);
    const PhysicsObservation after_reset = backend.run(budget);
    expect(after_reset.replay_hash == first.replay_hash, "reset 後の run が新規の run と一致する");
    expect(backend.body_capacity() >= capacity_before, "reset で確保済みの body 領域を縮めない");
}

/* {"責務": "test_step_budget_is_respected: max_steps で止まり、観測の長さは穴の数と一致する", "引数": "なし", "戻り値": "なし"} */
void test_step_budget_is_respected() {
    const PhysicsWorldSpec spec = make_spec();
    PhysicsBudget budget = make_budget(3);
    budget.max_steps = 1;
    const PhysicsObservation obs = run_once(spec, 3, budget);
    expect(obs.steps == 1, "max_steps=1 では1ステップで止まる");
    expect(obs.occupancy.size() == spec.targets.size(), "observation の長さは穴の数と一致する");
    expect(obs.move_mass.size() == spec.targets.size(), "move_mass の長さは穴の数と一致する");
    expect(obs.arrival_time.size() == spec.targets.size(), "arrival_time の長さは穴の数と一致する");
    expect(obs.collision_impulse.size() == spec.targets.size(), "collision_impulse の長さは穴の数と一致する");
    expect(sum(obs.occupancy) <= static_cast<double>(spec.body_count), "吸収数は body 数を超えない");
}

/* {"責務": "test_physics_contributes_to_result: 重力の有無で穴への到達が変わり、静的な配置の argmax だけで決まらない", "引数": "なし", "戻り値": "なし"} */
void test_physics_contributes_to_result() {
    PhysicsWorldSpec gravity_spec = make_spec();
    PhysicsWorldSpec no_gravity_spec = make_spec();
    no_gravity_spec.gravity = 0.0;
    const PhysicsObservation with_gravity = run_once(gravity_spec, 5, make_budget(5));
    const PhysicsObservation without_gravity = run_once(no_gravity_spec, 5, make_budget(5));
    expect(with_gravity.replay_hash != without_gravity.replay_hash, "重力の有無で観測が変わる");
}

/* {"責務": "test_invalid_inputs_are_rejected: 不正な spec・budget・reset 前の run を例外にする", "引数": "なし", "戻り値": "なし"} */
void test_invalid_inputs_are_rejected() {
    expect_throws("穴が空", [] {
        PhysicsWorldSpec spec = make_spec();
        spec.targets.clear();
        ToyBallBackend().reset(spec, 1);
    });
    expect_throws("move_index の重複", [] {
        PhysicsWorldSpec spec = make_spec();
        spec.targets[1].move_index = 0;
        ToyBallBackend().reset(spec, 1);
    });
    expect_throws("領域外の穴", [] {
        PhysicsWorldSpec spec = make_spec();
        spec.targets[0].x = 11.0;
        ToyBallBackend().reset(spec, 1);
    });
    expect_throws("body_count が0", [] {
        PhysicsWorldSpec spec = make_spec();
        spec.body_count = 0;
        ToyBallBackend().reset(spec, 1);
    });
    expect_throws("restitution が範囲外", [] {
        PhysicsWorldSpec spec = make_spec();
        spec.restitution = 1.5;
        ToyBallBackend().reset(spec, 1);
    });
    try {
        ToyBallBackend().run(make_budget(1));
        expect(false, "reset 前の run が例外を投げない");
    } catch (const std::logic_error&) {
    }
    expect_throws("dt が0", [] {
        ToyBallBackend backend;
        backend.reset(make_spec(), 1);
        PhysicsBudget budget = make_budget(1);
        budget.fixed_dt = 0.0;
        backend.run(budget);
    });
    expect_throws("max_bodies が body_count 未満", [] {
        ToyBallBackend backend;
        backend.reset(make_spec(), 1);
        PhysicsBudget budget = make_budget(1);
        budget.max_bodies = 4;
        backend.run(budget);
    });
    expect_throws("budget.seed と reset の seed の不一致", [] {
        ToyBallBackend backend;
        backend.reset(make_spec(), 1);
        backend.run(make_budget(2));
    });
}

} // namespace

int main() {
    test_replay_is_deterministic();
    test_seed_sensitivity();
    test_reset_reuse_matches_fresh_run();
    test_step_budget_is_respected();
    test_physics_contributes_to_result();
    test_invalid_inputs_are_rejected();
    if (failures != 0) {
        std::cerr << failures << " 件失敗\n";
        return 1;
    }
    std::cout << "physics_decision_backend_test: OK\n";
    return 0;
}
