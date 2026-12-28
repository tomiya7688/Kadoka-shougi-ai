#include "kadoka/physics/physics_collision.hpp"
#include "kadoka/physics/physics_reference_world.hpp"
#include "kadoka/physics/physics_selector.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::physics;

// 失敗件数を数える
int failures = 0;

/* { "責務": "条件を確認して失敗を数える", "処理": ["偽なら名前を出して件数を増やす"], "引数": { "condition": "条件", "name": "検査名" }, "戻り値": {}, "副作用": { "failures": "失敗時に増やす" }, "エラー": {}, "補足": [] } */
void check(bool condition, const std::string& name) {
    if (!condition) {
        ++failures;
        std::cout << "FAILED: " << name << '\n';
    }
}

/* { "責務": "std::invalid_argument を投げるかを確認する", "処理": ["関数を実行して例外を捕まえる"], "引数": { "fn": "処理" }, "戻り値": { "thrown": "投げたら true" }, "副作用": {}, "エラー": {}, "補足": [] } */
template <typename Fn> bool throws_invalid(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* { "責務": "試験用の剛体を作る", "処理": ["指定の形状で寸法 0.5 の剛体を返す"], "引数": { "id": "識別子", "kind": "形状", "position": "位置", "mode": "動かし方" }, "戻り値": { "body": "剛体" }, "副作用": {}, "エラー": {}, "補足": [] } */
PhysicsBodyDesc make_body(std::uint32_t id, ShapeKind kind, Vec3 position, BodyMode mode = BodyMode::kDynamic) {
    PhysicsBodyDesc body;
    body.id = id;
    body.shape.kind = kind;
    body.shape.radius = 0.5;
    body.shape.half_height = 0.5;
    body.shape.half_extents = Vec3{0.5, 0.5, 0.5};
    body.position = position;
    body.mass = 1.0;
    body.friction = 0.5;
    body.mode = mode;
    return body;
}

/* { "責務": "試験用の実行条件を作る", "処理": ["1/60 秒、240 step の条件を返す"], "引数": { "gravity_y": "重力の y 成分" }, "戻り値": { "config": "条件" }, "副作用": {}, "エラー": {}, "補足": [] } */
PhysicsWorldConfig make_config(double gravity_y) {
    PhysicsWorldConfig config;
    config.gravity = Vec3{0.0, gravity_y, 0.0};
    config.fixed_dt = 1.0 / 60.0;
    config.steps = 240;
    return config;
}

/* { "責務": "全ての形状の組の接触判定を確認する", "処理": ["重なる組は法線が a から b へ向き、離れた組は接触が無いことを確認する", "中心が一致する場合と回転した箱を確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_contacts() {
    const ShapeKind kinds[] = {ShapeKind::kSphere, ShapeKind::kBox, ShapeKind::kCapsule};
    for (const ShapeKind a : kinds) {
        for (const ShapeKind b : kinds) {
            const auto near_pair = find_contact(make_body(1, a, Vec3{}), make_body(2, b, Vec3{0.8, 0.0, 0.0}));
            check(near_pair && std::fabs(near_pair->depth - 0.2) < 1e-6 && near_pair->normal.x > 0.99, "重なる組");
            check(!find_contact(make_body(1, a, Vec3{}), make_body(2, b, Vec3{1.1, 0.0, 0.0})), "離れた組");
            check(find_contact(make_body(1, a, Vec3{}), make_body(2, b, Vec3{})).has_value(), "中心が一致する組");
        }
    }
    PhysicsBodyDesc tilted = make_body(2, ShapeKind::kBox, Vec3{1.15, 0.0, 0.0});
    tilted.rotation = Quaternion{0.0, 0.0, std::sin(0.3926990816987), std::cos(0.3926990816987)};
    check(find_contact(make_body(1, ShapeKind::kBox, Vec3{}), tilted).has_value(), "45度の箱は角が届く");
    check(std::fabs(vertical_extent(tilted) - std::sqrt(0.5)) < 1e-9, "45度の箱の鉛直半幅");
    check(std::fabs(vertical_extent(make_body(1, ShapeKind::kCapsule, Vec3{})) - 1.0) < 1e-9, "capsule の鉛直半幅");
}

/* { "責務": "剛体の積み重ねと static・kinematic の動きを確認する", "処理": ["静的な箱の上へ3形状を落として支えられることを確認する", "kinematic が dynamic を押すことを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_world_contacts() {
    for (const ShapeKind kind : {ShapeKind::kSphere, ShapeKind::kBox, ShapeKind::kCapsule}) {
        ReferencePhysicsWorld world(make_config(-9.8));
        world.add_body(make_body(1, ShapeKind::kBox, Vec3{0.0, 0.5, 0.0}, BodyMode::kStatic));
        world.add_body(make_body(2, kind, Vec3{0.0, 3.0, 0.0}));
        world.step(240);
        const PhysicsSnapshot s = world.snapshot();
        const double expected = kind == ShapeKind::kCapsule ? 2.0 : 1.5;
        check(std::fabs(s.bodies[1].position.y - expected) < 0.01, "静的な箱の上で止まる");
        check(s.bodies[0].position.y == 0.5, "static は動かない");
        check(throws_invalid([&] { world.apply_impulse(1, Vec3{1.0, 0.0, 0.0}); }), "static へ impulse は拒否");
    }
    ReferencePhysicsWorld world(make_config(0.0));
    PhysicsBodyDesc pusher = make_body(1, ShapeKind::kSphere, Vec3{0.0, 5.0, 0.0}, BodyMode::kKinematic);
    pusher.linear_velocity = Vec3{1.0, 0.0, 0.0};
    world.add_body(pusher);
    world.add_body(make_body(2, ShapeKind::kSphere, Vec3{1.5, 5.0, 0.0}));
    world.step(120);
    const PhysicsSnapshot s = world.snapshot();
    check(std::fabs(s.bodies[0].position.x - 2.0) < 1e-9, "kinematic は速度どおり進む");
    check(s.bodies[1].position.x >= s.bodies[0].position.x + 1.0 - 1e-9, "kinematic が dynamic を押す");
}

/* { "責務": "距離拘束と契約経由の操作を確認する", "処理": ["振り子の長さが保たれることと、2剛体の棒を確認する", "不正な拘束を拒否し、同じ入力の replay が一致することを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_constraints() {
    const Vec3 anchor{0.0, 10.0, 0.0};
    ConstraintDesc rod{1, 1, std::nullopt, anchor, 2.0, 2.0};
    ConstraintDesc link{2, 1, 2U, Vec3{}, 1.5, 1.5};
    std::uint64_t first = 0;
    for (int run = 0; run < 2; ++run) {
        ReferencePhysicsWorld reference(make_config(-9.8));
        IPhysicsWorld& world = reference;
        world.add_body(make_body(1, ShapeKind::kSphere, Vec3{2.0, 10.0, 0.0}));
        world.add_body(make_body(2, ShapeKind::kSphere, Vec3{3.5, 10.0, 0.0}));
        world.add_constraint(run == 0 ? rod : link);
        world.add_constraint(run == 0 ? link : rod);
        double worst = 0.0;
        for (const PhysicsSnapshot& frame : record_trajectory(world, 240).frames) {
            const Vec3& a = frame.bodies[0].position;
            const Vec3& b = frame.bodies[1].position;
            worst = std::max(worst, std::fabs(std::hypot(a.x, a.y - 10.0, a.z) - 2.0));
            worst = std::max(worst, std::fabs(std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) - 1.5));
        }
        check(worst < 0.05, "拘束の長さが保たれる");
        check(run == 0 || world.state_hash() == first, "登録順に依らず同じ state_hash");
        first = world.state_hash();
    }
    ReferencePhysicsWorld world(make_config(0.0));
    world.add_body(make_body(1, ShapeKind::kSphere, Vec3{0.0, 1.0, 0.0}));
    check(throws_invalid([&] { world.add_constraint(link); }), "未登録の剛体への拘束は拒否");
    check(throws_invalid([&] { world.add_constraint(ConstraintDesc{3, 1, std::nullopt, anchor, 2.0, 1.0}); }),
          "下限が上限を超える拘束は拒否");
    check(throws_invalid([&] { world.add_constraint(ConstraintDesc{3, 1, 1U, anchor, 0.0, 1.0}); }),
          "同じ剛体の拘束は拒否");
}

/* { "責務": "衝突型 Physics AI が合法手を選び、再現することを確認する", "処理": ["初期局面で2回選び、合法手の数・手・ハッシュが一致することを確認する", "評価器を差し替えられることを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_selector() {
    const kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    const CollisionSceneEncoder encoder;
    const NearestApproachEvaluator evaluator;
    const PhysicsSelection a = select_physics_move(position, encoder, evaluator);
    const PhysicsSelection b = select_physics_move(position, encoder, evaluator);
    check(a.candidates.size() == 30 && a.move.has_value(), "初期局面の30手から選ぶ");
    bool same = a.candidates.size() == b.candidates.size();
    for (std::size_t i = 0; same && i < a.candidates.size(); ++i) {
        same =
            a.candidates[i].score == b.candidates[i].score && a.candidates[i].state_hash == b.candidates[i].state_hash;
    }
    check(same, "候補の得点とハッシュが再現する");

    /* { "責務": "全候補を同点にする評価器", "処理": ["常に 0 を返す"] } */
    class Flat final : public PhysicsEvaluator {
      public:
        /* { "責務": "固定の得点を返す", "処理": ["0 を返す"], "引数": {}, "戻り値": { "score": "0" }, "副作用": {}, "エラー": {}, "補足": [] } */
        double evaluate(const PhysicsScene&, const PhysicsTrajectory&) const override {
            return 0.0;
        }
        /* { "責務": "版を返す", "処理": ["固定値を返す"], "引数": {}, "戻り値": { "version": "版" }, "副作用": {}, "エラー": {}, "補足": [] } */
        std::string version() const override {
            return "flat";
        }
    };
    const PhysicsSelection flat = select_physics_move(position, encoder, Flat{});
    check(flat.move && flat.move->to.file == flat.candidates[0].move.to.file &&
              flat.move->to.rank == flat.candidates[0].move.to.rank,
          "同点は列挙順の先頭");
}

} // namespace

/* { "責務": "接触・拘束・Physics AI の試験を実行する", "処理": ["各試験を実行して失敗件数を終了コードにする"], "引数": {}, "戻り値": { "exit_code": "成功は0" }, "副作用": { "標準出力": "結果を出す" }, "エラー": {}, "補足": [] } */
int main() {
    test_contacts();
    test_world_contacts();
    test_constraints();
    test_selector();
    if (failures != 0) {
        std::cout << failures << " checks failed\n";
        return 1;
    }
    std::cout << "physics collision and selector tests passed\n";
    return 0;
}
