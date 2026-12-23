#pragma once

/* {"責務": "ToyBallBackend: 外部物理ライブラリを使わない参照 backend。壁で囲まれた2D領域で点の body を重力下に固定刻みで落とし、穴に入った結果を観測する", "依存": ["kadoka_physics_decision（PhysicsDecisionBackend の I/F）"], "補足": "Box2D 等の代替ではなく、I/F・再現性・reset 再利用の検証に使う最小実装（Issue #383）。接触は点と穴の判定のみで、連続衝突判定は無い"} */

#include "kadoka/physics_decision/physics_decision_backend.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::physics_decision {

/* {"責務": "ToyBallBackend: PhysicsDecisionBackend の参照実装。reset の初期配置を保持し、run ごとにその初期状態から再シミュレーションする", "フィールド": {"spec_": "reset で受け取った世界の設定", "seed_": "reset の seed", "initial_": "reset で作った初期 body の一覧", "bodies_": "run 中の body の状態（reset で確保した領域を再利用する）"}, "処理": "初期配置は splitmix64 で seed から決める。各ステップで重力・移動・壁反射を行い、穴の半径内に入った body を吸収する", "補足": "同じ spec・seed・budget なら同じ観測と replay_hash になる。浮動小数の演算順序は固定している"} */
class ToyBallBackend final : public PhysicsDecisionBackend {
  public:
    /* {"責務": "reset: 世界の設定と seed から初期 body の配置と速度を作る", "引数": {"spec": "世界の設定", "seed": "初期配置の seed"}, "戻り値": "なし", "処理": "spec を検証し、body ごとに seed 由来の値で位置と速度を決めて initial_ に保存する。bodies_ の確保済み領域は再利用する", "エラー": "spec が不正なら std::invalid_argument"} */
    void reset(const PhysicsWorldSpec& spec, std::uint64_t seed) override;

    /* {"責務": "run: reset の初期状態から budget の範囲で固定刻みに進め、穴ごとの観測を返す", "引数": {"budget": "ステップ数・刻み幅・body 上限・seed"}, "戻り値": "PhysicsObservation（穴の添字順）", "処理": "全 body が吸収されたら止める。各ステップで速度に重力を加え、位置を進め、壁で反射し、穴の判定を行う", "エラー": "reset 前、または budget が不正なら例外"} */
    PhysicsObservation run(const PhysicsBudget& budget) override;

    /* {"責務": "body_capacity: body の状態に確保済みの領域の大きさを返す（再利用の確認用）", "引数": "なし", "戻り値": "確保済みの body 数の上限"} */
    std::size_t body_capacity() const;

  private:
    /* {"責務": "Body: 点の body の位置・速度・吸収の有無を保持する", "フィールド": {"x": "x 座標", "y": "y 座標（下向きが正）", "vx": "x 方向の速度", "vy": "y 方向の速度", "alive": "まだ穴に入っていなければ true"}} */
    struct Body {
        double x = 0.0;
        double y = 0.0;
        double vx = 0.0;
        double vy = 0.0;
        bool alive = true;
    };

    PhysicsWorldSpec spec_{};
    std::uint64_t seed_ = 0;
    bool ready_ = false;
    std::vector<Body> initial_{};
    std::vector<Body> bodies_{};
};

} // namespace kadoka::physics_decision
