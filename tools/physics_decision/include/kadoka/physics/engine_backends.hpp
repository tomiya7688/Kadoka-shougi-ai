#pragma once

#include "kadoka/physics/physics_decision.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace kadoka::physics {

/* {
  "責務": { "Box2DBackend": "Box2D v3 を使う PhysicsDecisionBackend。Box2D の型は公開しない" },
  "フィールド": {
    "spec_": "登録した世界の定義",
    "bodies_": "seed から作った初期状態（参照実装と同じ配置）",
    "seed_": "登録した seed",
    "ready_": "reset 済みか"
  },
  "補足": ["接触の履歴が結果へ影響しないよう、run ごとに engine の world を作り直す"]
} */
class Box2DBackend final : public PhysicsDecisionBackend {
  public:
    /* {
      "責務": { "reset": "世界の定義と seed を登録する" },
      "引数": {
        "spec": "世界の定義",
        "seed": "乱数種"
      },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "spec が不正" }
    } */
    void reset(const PhysicsWorldSpec& spec, std::uint64_t seed) override;

    /* {
      "責務": { "run": "Box2D で budget の上限まで simulation する" },
      "引数": { "budget": "上限と時間刻み" },
      "戻り値": { "observation": "結果" },
      "エラー": {
        "std::logic_error": "reset の前に呼ばれた",
        "std::invalid_argument": "budget が不正"
      }
    } */
    PhysicsObservation run(const PhysicsBudget& budget) override;

  private:
    PhysicsWorldSpec spec_;
    std::vector<PhysicsBody> bodies_;
    std::uint64_t seed_ = 0;
    bool ready_ = false;
};

/* {
  "責務": { "ChipmunkBackend": "Chipmunk2D を使う PhysicsDecisionBackend。Chipmunk の型は公開しない" },
  "フィールド": {
    "spec_": "登録した世界の定義",
    "bodies_": "seed から作った初期状態（参照実装と同じ配置）",
    "seed_": "登録した seed",
    "ready_": "reset 済みか"
  },
  "補足": ["接触の履歴が結果へ影響しないよう、run ごとに engine の space を作り直す"]
} */
class ChipmunkBackend final : public PhysicsDecisionBackend {
  public:
    /* {
      "責務": { "reset": "世界の定義と seed を登録する" },
      "引数": {
        "spec": "世界の定義",
        "seed": "乱数種"
      },
      "戻り値": {},
      "エラー": { "std::invalid_argument": "spec が不正" }
    } */
    void reset(const PhysicsWorldSpec& spec, std::uint64_t seed) override;

    /* {
      "責務": { "run": "Chipmunk2D で budget の上限まで simulation する" },
      "引数": { "budget": "上限と時間刻み" },
      "戻り値": { "observation": "結果" },
      "エラー": {
        "std::logic_error": "reset の前に呼ばれた",
        "std::invalid_argument": "budget が不正"
      }
    } */
    PhysicsObservation run(const PhysicsBudget& budget) override;

  private:
    PhysicsWorldSpec spec_;
    std::vector<PhysicsBody> bodies_;
    std::uint64_t seed_ = 0;
    bool ready_ = false;
};

} // namespace kadoka::physics
