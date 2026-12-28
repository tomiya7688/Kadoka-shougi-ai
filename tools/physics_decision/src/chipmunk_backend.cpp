#include "engine_loop.hpp"
#include "kadoka/physics/engine_backends.hpp"

#include <chipmunk/chipmunk.h>
#include <cmath>
#include <stdexcept>

namespace kadoka::physics {

namespace {

using detail::kEngineScale;
using detail::Vec;

/* {
  "責務": { "ChipmunkWorld": "1回の run の cpSpace と物体を所有し、共通ループの adapter を提供する" },
  "フィールド": {
    "space_": "Chipmunk の space",
    "bodies_": "動く物体（取り除いた物体は nullptr）",
    "shapes_": "動く物体の形（取り除いた物体は nullptr）",
    "static_shapes_": "壁と障害物の形"
  }
} */
class ChipmunkWorld {
  public:
    /* {
      "責務": { "ChipmunkWorld": "壁・障害物・物体を持つ space を作る" },
      "処理": [
        "反発係数は2つの形の積になるため平方根を各形に設定する",
        "壁は高速な物体がすり抜けないよう、世界の外側へ太らせた線分にする"
      ],
      "引数": {
        "spec": "世界の定義",
        "initial": "初期状態"
      },
      "戻り値": {}
    } */
    ChipmunkWorld(const PhysicsWorldSpec& spec, const std::vector<PhysicsBody>& initial) : space_(cpSpaceNew()) {
        const double elasticity = std::sqrt(spec.restitution);
        cpBody* ground = cpSpaceGetStaticBody(space_);
        const double w = spec.width * kEngineScale;
        const double h = spec.height * kEngineScale;
        const double t = 10.0; // #383 壁の太さ（engine 単位）
        const cpVect ends[4][2] = {{cpv(-t, -t), cpv(w + t, -t)},
                                   {cpv(w + t, -t), cpv(w + t, h + t)},
                                   {cpv(w + t, h + t), cpv(-t, h + t)},
                                   {cpv(-t, h + t), cpv(-t, -t)}};
        for (const auto& end : ends) {
            add_static(cpSegmentShapeNew(ground, end[0], end[1], t), elasticity);
        }
        for (const PhysicsObstacle& obstacle : spec.obstacles) {
            add_static(cpCircleShapeNew(ground, obstacle.radius * kEngineScale,
                                        cpv(obstacle.x * kEngineScale, obstacle.y * kEngineScale)),
                       elasticity);
        }
        const double radius = spec.body_radius * kEngineScale;
        for (const PhysicsBody& body : initial) {
            cpBody* ball = cpSpaceAddBody(space_, cpBodyNew(spec.body_mass, INFINITY));
            cpBodySetPosition(ball, cpv(body.x * kEngineScale, body.y * kEngineScale));
            cpShape* shape = cpSpaceAddShape(space_, cpCircleShapeNew(ball, radius, cpvzero));
            cpShapeSetElasticity(shape, elasticity);
            cpShapeSetFriction(shape, 0.0);
            bodies_.push_back(ball);
            shapes_.push_back(shape);
        }
    }

    ChipmunkWorld(const ChipmunkWorld&) = delete;
    ChipmunkWorld& operator=(const ChipmunkWorld&) = delete;

    /* {
      "責務": { "~ChipmunkWorld": "物体・形・space を解放する" },
      "引数": {},
      "戻り値": {}
    } */
    ~ChipmunkWorld() {
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            remove(i);
        }
        for (cpShape* shape : static_shapes_) {
            cpSpaceRemoveShape(space_, shape);
            cpShapeFree(shape);
        }
        cpSpaceFree(space_);
    }

    /* {
      "責務": { "position": "物体の位置を返す" },
      "引数": { "i": "物体の添字" },
      "戻り値": { "position": "engine 単位の位置" }
    } */
    Vec position(const std::size_t i) const {
        const cpVect p = cpBodyGetPosition(bodies_[i]);
        return Vec{p.x, p.y};
    }

    /* {
      "責務": { "velocity": "物体の速度を返す" },
      "引数": { "i": "物体の添字" },
      "戻り値": { "velocity": "engine 単位の速度" }
    } */
    Vec velocity(const std::size_t i) const {
        const cpVect v = cpBodyGetVelocity(bodies_[i]);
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
        cpBodySetVelocity(bodies_[i], cpv(v.x, v.y));
    }

    /* {
      "責務": { "step": "space を1ステップ進める" },
      "引数": { "dt": "時間刻み（秒）" },
      "戻り値": {}
    } */
    void step(const double dt) {
        cpSpaceStep(space_, dt);
    }

    /* {
      "責務": { "remove": "物体と形を space から取り除いて解放する。解放済みなら何もしない" },
      "引数": { "i": "物体の添字" },
      "戻り値": {}
    } */
    void remove(const std::size_t i) {
        if (bodies_[i] == nullptr) {
            return;
        }
        cpSpaceRemoveShape(space_, shapes_[i]);
        cpSpaceRemoveBody(space_, bodies_[i]);
        cpShapeFree(shapes_[i]);
        cpBodyFree(bodies_[i]);
        shapes_[i] = nullptr;
        bodies_[i] = nullptr;
    }

  private:
    /* {
      "責務": { "add_static": "固定の形を space へ加える" },
      "引数": {
        "shape": "作成した形",
        "elasticity": "反発係数"
      },
      "戻り値": {}
    } */
    void add_static(cpShape* shape, const double elasticity) {
        cpShapeSetElasticity(shape, elasticity);
        cpShapeSetFriction(shape, 0.0);
        static_shapes_.push_back(cpSpaceAddShape(space_, shape));
    }

    cpSpace* space_;
    std::vector<cpBody*> bodies_;
    std::vector<cpShape*> shapes_;
    std::vector<cpShape*> static_shapes_;
};

} // namespace

void ChipmunkBackend::reset(const PhysicsWorldSpec& spec, const std::uint64_t seed) {
    ready_ = false;
    PointMassWorld initial;
    initial.reset(spec, seed);
    spec_ = spec;
    bodies_ = initial.bodies();
    seed_ = seed;
    ready_ = true;
}

PhysicsObservation ChipmunkBackend::run(const PhysicsBudget& budget) {
    if (!ready_) {
        throw std::logic_error("reset の前に run が呼ばれました");
    }
    validate_budget(budget, spec_.body_count);
    if (budget.seed != seed_) {
        throw std::invalid_argument("budget.seed が reset の seed と一致しません");
    }
    ChipmunkWorld world(spec_, bodies_);
    return detail::run_engine(world, spec_, bodies_, budget);
}

} // namespace kadoka::physics
