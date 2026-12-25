#pragma once

// {
//   責務: [3D Physics Decision Backend の参照実装として、床（y=0 の平面）と dynamic な球だけを固定 timestep で進める IPhysicsWorld 実装を提供する。Jolt などの外部 engine は使わない],
//   依存: [kadoka_shogi_physics_backend の physics_contract]
// }

#include "kadoka/physics/physics_contract.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::physics {

/* { "責務": { "BodySnapshot": "ある時点の1つの剛体の位置と並進速度を保持する" }, "フィールド": { "id": "剛体の識別子", "position": "位置（m）", "linear_velocity": "並進速度（m/s）" }, "補足": ["角速度は v0 の参照実装では積分しないため含めない"] } */
struct BodySnapshot {
    std::uint32_t id = 0;
    Vec3 position;
    Vec3 linear_velocity;
};

/* { "責務": { "PhysicsSnapshot": "ある時点の世界全体の状態を保持する。軌跡は step(1) と snapshot の繰り返しで得る" }, "フィールド": { "completed_steps": "その時点までに進んだ step 数", "bodies": "剛体の状態。id の昇順に並ぶ" } } */
struct PhysicsSnapshot {
    std::uint32_t completed_steps = 0;
    std::vector<BodySnapshot> bodies;
};

/* { "責務": { "ReferencePhysicsWorld": "床と dynamic な球だけを扱う固定 timestep の参照実装。力・impulse の適用、snapshot、決定論的な state_hash を提供する" }, "処理": ["semi-implicit Euler で並進を進める", "球と床の接触では反発係数と Coulomb 摩擦の上限で速度を更新する"], "フィールド": { "config_": "実行条件", "bodies_": "登録順に並んだ剛体の状態", "completed_steps_": "進んだ step 数" }, "補足": ["v0 の参照実装は backend が kAuto の時だけ受け付ける（Jolt adapter は #383 の依存先）", "box・capsule・static・kinematic の剛体は拒否する（#383 の物理エンジン基盤に依存）", "剛体どうしの衝突は扱わない（v0 の床と球だけ）", "乱数を使わないため seed は結果に影響しない"] } */
class ReferencePhysicsWorld final : public IPhysicsWorld {
  private:
    /* { "責務": { "BodyState": "1つの剛体の現在の状態と、次の1 step に効く力を保持する" }, "フィールド": { "desc": "現在の状態を含む剛体の記述", "pending_force": "次の1 step に効く力" } } */
    struct BodyState {
        PhysicsBodyDesc desc;
        Vec3 pending_force;
    };

  public:
    /* { "責務": "実行条件を検査して参照実装を作る", "処理": ["validate_config で実行条件を検査する", "backend が kAuto か確認する"], "引数": { "config": "実行条件" }, "戻り値": {}, "副作用": {}, "エラー": { "不正な実行条件": "std::invalid_argument を投げる", "未対応の backend": "std::invalid_argument を投げる" }, "補足": [] } */
    explicit ReferencePhysicsWorld(PhysicsWorldConfig config);

    /* { "責務": "床と球だけの条件を満たす剛体を登録する", "処理": ["validate_body で剛体を検査する", "mode が dynamic で shape が sphere か確認する", "剛体数の上限と id の重複を確認する", "登録順に末尾へ追加する"], "引数": { "body": "登録する剛体の初期状態" }, "戻り値": {}, "副作用": { "bodies_": "剛体を1つ追加する" }, "エラー": { "不正な剛体": "std::invalid_argument を投げる", "未対応の形状や mode": "std::invalid_argument を投げる", "剛体数の超過": "std::invalid_argument を投げる", "id の重複": "std::invalid_argument を投げる" }, "補足": [] } */
    void add_body(const PhysicsBodyDesc& body) override;

    /* { "責務": "固定 timestep の step を進める", "処理": ["validate_step_input で予算を確認する", "1 step ずつ重力・力・接触を適用して進める"], "引数": { "step_count": "進める step 数（1 以上）" }, "戻り値": {}, "副作用": { "bodies_": "位置と速度が進む", "completed_steps_": "step 数が増える", "pending_force": "力は直後の1 step だけ有効で、その後 0 に戻る" }, "エラー": { "予算超過": "std::invalid_argument を投げる" }, "補足": [] } */
    void step(std::uint32_t step_count) override;

    /* { "責務": "決定論的な状態ハッシュを返す", "処理": ["現在の剛体の状態を config と同じ規則で scene_hash へ入れる", "config.steps の位置へ completed_steps_ を入れ、進んだ step 数も反映する", "剛体を id の昇順に並べ、次の1 step に効く力を続けて入れる"], "引数": {}, "戻り値": { "state_hash": "現在状態のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["同じ実行条件と同じ剛体の初期状態なら、登録順に依らず同じ値になる", "未適用の力も次の step の結果を変えるため含める"] } */
    std::uint64_t state_hash() const override;

    /* { "責務": "次の1 step だけ有効な力を球へ加える", "処理": ["id の剛体を探す", "力を pending_force へ加算する"], "引数": { "id": "対象の剛体の識別子", "force": "力（N）" }, "戻り値": {}, "副作用": { "pending_force": "力を加算する" }, "エラー": { "未登録の id": "std::invalid_argument を投げる", "有限でない力": "std::invalid_argument を投げる" }, "補足": [] } */
    void apply_force(std::uint32_t id, const Vec3& force);

    /* { "責務": "球へ impulse を与え、速度を即座に変える", "処理": ["id の剛体を探す", "impulse を質量で割って速度へ加える"], "引数": { "id": "対象の剛体の識別子", "impulse": "力積（N・s）" }, "戻り値": {}, "副作用": { "linear_velocity": "速度を変える" }, "エラー": { "未登録の id": "std::invalid_argument を投げる", "有限でない impulse": "std::invalid_argument を投げる" }, "補足": [] } */
    void apply_impulse(std::uint32_t id, const Vec3& impulse);

    /* { "責務": "現在の世界の状態を id 昇順の snapshot として返す", "処理": ["剛体の位置と速度を複写する", "id の昇順に並べる"], "引数": {}, "戻り値": { "snapshot": "現在の状態" }, "副作用": {}, "エラー": {}, "補足": [] } */
    PhysicsSnapshot snapshot() const;

    /* { "責務": "進んだ step 数を返す", "処理": ["completed_steps_ を返す"], "引数": {}, "戻り値": { "completed_steps": "進んだ step 数" }, "副作用": {}, "エラー": {}, "補足": [] } */
    std::uint32_t completed_steps() const;

  private:
    /* { "責務": "id の剛体の状態を参照として返す", "処理": ["bodies_ を登録順に走査して id が一致する要素を返す"], "引数": { "id": "剛体の識別子" }, "戻り値": { "state": "該当する剛体の状態" }, "副作用": {}, "エラー": { "未登録の id": "std::invalid_argument を投げる" }, "補足": [] } */
    BodyState& body_by_id(std::uint32_t id);

    /* { "責務": "1 step の重力・力・接触を適用して進める", "処理": ["各剛体の速度に重力と力による加速度を積む", "位置を速度で進める", "床との接触を解決する", "pending_force を 0 に戻す"], "引数": {}, "戻り値": {}, "副作用": { "bodies_": "状態が進む", "completed_steps_": "1 増える" }, "エラー": {}, "補足": ["semi-implicit Euler を使う"] } */
    void advance_one_step();

    PhysicsWorldConfig config_;
    std::vector<BodyState> bodies_;
    std::uint32_t completed_steps_ = 0;
};

/* { "責務": { "PhysicsTrajectory": "step ごとの snapshot の列を保持する。frames[k] は k step 進んだ時点の状態を表す" }, "フィールド": { "frames": "初期状態（0 step）から最終 step まで、1 step ずつの snapshot の列" }, "補足": ["frames の要素数は step 数 + 1 になる"] } */
struct PhysicsTrajectory {
    std::vector<PhysicsSnapshot> frames;
};

/* { "責務": "参照実装を step_count 回 step(1) で進め、初期状態を含む 1 step ごとの軌跡を返す", "処理": ["step_count が 0 なら拒否する", "初期状態の snapshot を記録する", "step(1) と snapshot を step_count 回繰り返す"], "引数": { "world": "進める参照実装（呼び出し後は進んだ状態になる）", "step_count": "進める step 数（1 以上）" }, "戻り値": { "trajectory": "初期状態を含む軌跡" }, "副作用": { "world": "step_count 分だけ状態が進む" }, "エラー": { "step_count が 0": "std::invalid_argument を投げる", "予算超過": "World の step が std::invalid_argument を投げる" }, "補足": ["軌跡は step(1) の繰り返しで得るため、1 回の step(N) と結果が一致する"] } */
PhysicsTrajectory record_trajectory(ReferencePhysicsWorld& world, std::uint32_t step_count);

} // namespace kadoka::physics
