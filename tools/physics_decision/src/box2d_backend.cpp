#include "engine_loop.hpp"
#include "kadoka/physics/engine_backends.hpp"

#include <box2d/box2d.h>
#include <stdexcept>

namespace kadoka::physics {

namespace {

using detail::kEngineScale;
using detail::Vec;

/* {
  "責務": { "Box2DWorld": "1回の run の Box2D world を所有し、共通ループの adapter を提供する" },
  "フィールド": {
    "world_": "Box2D world",
    "bodies_": "物体の識別子"
  }
} */
class Box2DWorld {
  public:
    /* {
      "責務": { "Box2DWorld": "壁・障害物・物体を持つ world を作る" },
      "処理": ["重力0と反発係数を設定する", "壁の線分と固定の円と動く円を作る"],
      "引数": {
        "spec": "世界の定義",
        "initial": "初期状態"
      },
      "戻り値": {}
    } */
    Box2DWorld(const PhysicsWorldSpec& spec, const std::vector<PhysicsBody>& initial) {
        b2WorldDef world_def = b2DefaultWorldDef();
        world_def.gravity = b2Vec2{0.0F, 0.0F};
        world_def.restitutionThreshold = 0.0F;
        world_def.enableSleep = false;
        world_ = b2CreateWorld(&world_def);

        b2ShapeDef shape = b2DefaultShapeDef();
        shape.material.restitution = static_cast<float>(spec.restitution);
        shape.material.friction = 0.0F;

        const b2BodyDef ground_def = b2DefaultBodyDef();
        const b2BodyId ground = b2CreateBody(world_, &ground_def);
        const auto w = static_cast<float>(spec.width * kEngineScale);
        const auto h = static_cast<float>(spec.height * kEngineScale);
        const b2Segment walls[] = {
            {{0.0F, 0.0F}, {w, 0.0F}}, {{w, 0.0F}, {w, h}}, {{w, h}, {0.0F, h}}, {{0.0F, h}, {0.0F, 0.0F}}};
        for (const b2Segment& wall : walls) {
            b2CreateSegmentShape(ground, &shape, &wall);
        }
        for (const PhysicsObstacle& obstacle : spec.obstacles) {
            const b2Circle circle{
                {static_cast<float>(obstacle.x * kEngineScale), static_cast<float>(obstacle.y * kEngineScale)},
                static_cast<float>(obstacle.radius * kEngineScale)};
            b2CreateCircleShape(ground, &shape, &circle);
        }

        const b2Circle ball{{0.0F, 0.0F}, static_cast<float>(spec.body_radius * kEngineScale)};
        // 密度は質量 body_mass になる値にする
        shape.density = static_cast<float>(spec.body_mass / (B2_PI * ball.radius * ball.radius));
        bodies_.reserve(initial.size());
        for (const PhysicsBody& body : initial) {
            b2BodyDef def = b2DefaultBodyDef();
            def.type = b2_dynamicBody;
            def.fixedRotation = true;
            def.position = b2Vec2{static_cast<float>(body.x * kEngineScale), static_cast<float>(body.y * kEngineScale)};
            bodies_.push_back(b2CreateBody(world_, &def));
            b2CreateCircleShape(bodies_.back(), &shape, &ball);
        }
    }

    Box2DWorld(const Box2DWorld&) = delete;
    Box2DWorld& operator=(const Box2DWorld&) = delete;

    /* {
      "責務": { "~Box2DWorld": "world を破棄する" },
      "引数": {},
      "戻り値": {}
    } */
    ~Box2DWorld() {
        b2DestroyWorld(world_);
    }

    /* {
      "責務": { "position": "物体の位置を返す" },
      "引数": { "i": "物体の添字" },
      "戻り値": { "position": "engine 単位の位置" }
    } */
    Vec position(const std::size_t i) const {
        const b2Vec2 p = b2Body_GetPosition(bodies_[i]);
        return Vec{p.x, p.y};
    }

    /* {
      "責務": { "velocity": "物体の速度を返す" },
      "引数": { "i": "物体の添字" },
      "戻り値": { "velocity": "engine 単位の速度" }
    } */
    Vec velocity(const std::size_t i) const {
        const b2Vec2 v = b2Body_GetLinearVelocity(bodies_[i]);
        return Vec{v.x, v.y};
    }

    /* {
      "責務": { "set_velocity": "物体の速度を設定する" },
      "引数": {
        "i": "物体の添字",
        "v": "engine 単位の速度"
      },
      "戻り値": {}
    } */
    void set_velocity(const std::size_t i, const Vec v) {
        b2Body_SetLinearVelocity(bodies_[i], b2Vec2{static_cast<float>(v.x), static_cast<float>(v.y)});
    }

    /* {
      "責務": { "step": "world を1ステップ進める" },
      "引数": { "dt": "時間刻み（秒）" },
      "戻り値": {}
    } */
    void step(const double dt) {
        b2World_Step(world_, static_cast<float>(dt), 4); // #383 Box2D の推奨の sub step 数
    }

    /* {
      "責務": { "remove": "捕獲した物体を world から取り除く" },
      "引数": { "i": "物体の添字" },
      "戻り値": {}
    } */
    void remove(const std::size_t i) {
        b2DestroyBody(bodies_[i]);
    }

  private:
    b2WorldId world_{};
    std::vector<b2BodyId> bodies_;
};

} // namespace

void Box2DBackend::reset(const PhysicsWorldSpec& spec, const std::uint64_t seed) {
    ready_ = false;
    PointMassWorld initial;
    initial.reset(spec, seed);
    spec_ = spec;
    bodies_ = initial.bodies();
    seed_ = seed;
    ready_ = true;
}

PhysicsObservation Box2DBackend::run(const PhysicsBudget& budget) {
    if (!ready_) {
        throw std::logic_error("reset の前に run が呼ばれました");
    }
    validate_budget(budget, spec_.body_count);
    if (budget.seed != seed_) {
        throw std::invalid_argument("budget.seed が reset の seed と一致しません");
    }
    Box2DWorld world(spec_, bodies_);
    return detail::run_engine(world, spec_, bodies_, budget);
}

} // namespace kadoka::physics
