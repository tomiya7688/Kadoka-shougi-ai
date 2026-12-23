#pragma once

/* {"責務": "Physics Decision Backend の共通I/Fを提供する。合法手を物理世界の穴へ写像し、固定刻みのシミュレーション結果（PhysicsObservation）を返す。物理エンジンの型は公開しない", "依存": [], "補足": "Box2D・Chipmunk2D 等の型はこのヘッダに現れない（Issue #383）"} */

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::physics_decision {

/* {"責務": "PhysicsTarget: 合法手1つに対応する穴（ゴール）を表す", "フィールド": {"move_index": "対応する合法手の添字（move_id 相当）。同じ spec 内で一意", "x": "穴の中心の x 座標（0以上 width 以下）", "y": "穴の中心の y 座標（0以上 height 以下）", "radius": "穴の半径（0より大きい有限値）"}} */
struct PhysicsTarget {
    std::uint32_t move_index = 0;
    double x = 0.0;
    double y = 0.0;
    double radius = 0.0;
};

/* {"責務": "PhysicsWorldSpec: 1回のシミュレーションの世界（領域・重力・反発・body 数・穴）の設定を保持する", "フィールド": {"width": "世界の幅（0より大きい有限値）", "height": "世界の高さ（0より大きい有限値）。y は下向きが正", "gravity": "下向きの重力加速度（有限値）", "restitution": "壁での反発係数（0以上1以下）", "body_count": "動かす body の数（1以上。budget の max_bodies 以下）", "targets": "穴の一覧（1つ以上。observation の添字はこの順）"}, "補足": "領域は壁で囲まれ、body は点として扱う。外部の障害物は持たない"} */
struct PhysicsWorldSpec {
    double width = 1.0;
    double height = 1.0;
    double gravity = 1.0;
    double restitution = 0.5;
    std::uint32_t body_count = 0;
    std::vector<PhysicsTarget> targets{};
};

/* {"責務": "PhysicsBudget: 1回のシミュレーションの上限（ステップ数・刻み幅・body 上限・seed）を保持する", "フィールド": {"max_steps": "シミュレーションの最大ステップ数（1以上）", "fixed_dt": "固定刻み幅（秒相当。0より大きい有限値）", "max_bodies": "body 数の上限（spec.body_count 以上）", "seed": "reset に渡した seed と一致しなければならない。observation に記録する"}} */
struct PhysicsBudget {
    std::uint32_t max_steps = 0;
    double fixed_dt = 0.0;
    std::uint32_t max_bodies = 0;
    std::uint64_t seed = 0;
};

/* {"責務": "PhysicsObservation: 1回のシミュレーションの観測値を穴ごとに保持する。MoveDecoder はこれから着手を選ぶ", "フィールド": {"move_mass": "穴に入った body の質量の合計（穴の添字順）", "arrival_time": "穴に最初に入った時刻。未到達は +inf", "collision_impulse": "穴に入った時の運動量の大きさ（質量×速さ）の合計", "occupancy": "穴に入った body の数", "steps": "実行したステップ数", "replay_hash": "最終状態と観測値から作る決定的な64bitハッシュ。同じ入力なら同じ値"}} */
struct PhysicsObservation {
    std::vector<double> move_mass{};
    std::vector<double> arrival_time{};
    std::vector<double> collision_impulse{};
    std::vector<double> occupancy{};
    std::uint64_t steps = 0;
    std::uint64_t replay_hash = 0;
};

/* {"責務": "PhysicsDecisionBackend: 物理 backend の差し替え可能な共通境界。reset で世界を作り、run で固定刻みに進めて観測を返す", "処理": "reset は spec と seed から初期状態を作る。run は reset の初期状態から budget の範囲で毎回シミュレーションをやり直す（再現可能）", "補足": "実装は同じ入力に対して同じ観測を返すこと。不正な入力は std::invalid_argument を投げる"} */
class PhysicsDecisionBackend {
  public:
    virtual ~PhysicsDecisionBackend() = default;

    /* {"責務": "reset: 世界の設定と seed から初期状態を作る（既存の確保済み領域は再利用する）", "引数": {"spec": "世界の設定", "seed": "初期配置に使う seed"}, "戻り値": "なし", "エラー": "spec が不正なら std::invalid_argument"} */
    virtual void reset(const PhysicsWorldSpec& spec, std::uint64_t seed) = 0;

    /* {"責務": "run: reset の初期状態から budget の範囲でシミュレーションを行い、観測を返す", "引数": {"budget": "ステップ数・刻み幅・上限・seed"}, "戻り値": "PhysicsObservation", "エラー": "budget が不正、reset 前、または seed が reset と異なる時は例外"} */
    virtual PhysicsObservation run(const PhysicsBudget& budget) = 0;
};

/* {"責務": "validate_world_spec: PhysicsWorldSpec の各値と穴の整合（範囲・一意性）を検査する", "引数": {"spec": "検査する設定"}, "戻り値": "なし（不正なら例外）", "エラー": "不正な値・穴の重複した move_index・領域外の穴は std::invalid_argument"} */
void validate_world_spec(const PhysicsWorldSpec& spec);

/* {"責務": "validate_for_run: 1回の run の budget が spec と reset の seed に合うかを検査する", "引数": {"spec": "reset に渡した設定", "budget": "run に渡す上限", "reset_seed": "reset に渡した seed"}, "戻り値": "なし（不正なら例外）", "エラー": "max_steps・fixed_dt・max_bodies・seed の不整合は std::invalid_argument"} */
void validate_for_run(const PhysicsWorldSpec& spec, const PhysicsBudget& budget, std::uint64_t reset_seed);

} // namespace kadoka::physics_decision
