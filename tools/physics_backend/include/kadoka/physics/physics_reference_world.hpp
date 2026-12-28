#pragma once

// {
//   責務: [3D Physics Decision Backend の参照実装として、床（y=0 の平面）と primitive 形状の剛体・距離拘束を固定 timestep で進める IPhysicsWorld 実装を提供する。Jolt などの外部 engine は使わない],
//   依存: [kadoka_shogi_physics_backend の physics_contract]
// }

#include "kadoka/physics/physics_contract.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::physics {

/* { "責務": { "ReferencePhysicsWorld": "sphere・box・capsule の剛体と距離拘束を固定 timestep で進める参照実装" }, "処理": ["semi-implicit Euler で並進を進め、拘束・剛体どうし・床の接触を id 順に反復で解く"], "フィールド": { "config_": "実行条件", "bodies_": "剛体の状態", "constraints_": "拘束（id 昇順）", "completed_steps_": "進んだ step 数" }, "補足": ["backend は kAuto だけを受け付ける", "回転は積分せず、向きは初期値のまま保つ（#384）", "乱数を使わないため seed は結果に影響しない"] } */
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

    /* { "責務": "剛体を検査して登録する", "処理": ["validate_body、剛体数の上限、id の重複、static の速度 0 を確認する", "id 昇順の位置へ挿入する"], "引数": { "body": "登録する剛体の初期状態" }, "戻り値": {}, "副作用": { "bodies_": "剛体を1つ追加する" }, "エラー": { "不正な剛体": "std::invalid_argument を投げる" }, "補足": [] } */
    void add_body(const PhysicsBodyDesc& body) override;

    /* { "責務": "拘束を検査して登録する", "処理": ["validate_constraint、本数の上限、id の重複、剛体の存在、dynamic を含むことを確認する"], "引数": { "constraint": "登録する拘束" }, "戻り値": {}, "副作用": { "constraints_": "拘束を1つ追加する" }, "エラー": { "不正な拘束": "std::invalid_argument を投げる" }, "補足": [] } */
    void add_constraint(const ConstraintDesc& constraint) override;

    /* { "責務": "固定 timestep の step を進める", "処理": ["validate_step_input で予算を確認し、1 step ずつ進める"], "引数": { "step_count": "進める step 数（1 以上）" }, "戻り値": {}, "副作用": { "bodies_": "状態が進む", "completed_steps_": "増える" }, "エラー": { "予算超過": "std::invalid_argument を投げる" }, "補足": [] } */
    void step(std::uint32_t step_count) override;

    /* { "責務": "決定論的な状態ハッシュを返す", "処理": ["剛体を scene_hash で集約し、未適用の力と拘束を続けて入れる"], "引数": {}, "戻り値": { "state_hash": "現在状態のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["登録順に依らない"] } */
    std::uint64_t state_hash() const override;

    /* { "責務": "次の1 step だけ有効な力を加える", "処理": ["力を積む"], "引数": { "id": "剛体の識別子", "force": "力（N）" }, "戻り値": {}, "副作用": { "pending_force": "力を加算する" }, "エラー": { "未登録・非 dynamic・有限でない": "std::invalid_argument を投げる" }, "補足": [] } */
    void apply_force(std::uint32_t id, const Vec3& force) override;

    /* { "責務": "impulse で速度を即座に変える", "処理": ["impulse を質量で割って速度へ加える"], "引数": { "id": "剛体の識別子", "impulse": "力積（N・s）" }, "戻り値": {}, "副作用": { "linear_velocity": "速度を変える" }, "エラー": { "未登録・非 dynamic・有限でない": "std::invalid_argument を投げる" }, "補足": [] } */
    void apply_impulse(std::uint32_t id, const Vec3& impulse) override;

    /* { "責務": "現在の状態を id 昇順の snapshot として返す", "処理": ["位置と速度を複写する"], "引数": {}, "戻り値": { "snapshot": "現在の状態" }, "副作用": {}, "エラー": {}, "補足": [] } */
    PhysicsSnapshot snapshot() const override;

    /* { "責務": "進んだ step 数を返す", "処理": ["completed_steps_ を返す"], "引数": {}, "戻り値": { "completed_steps": "進んだ step 数" }, "副作用": {}, "エラー": {}, "補足": [] } */
    std::uint32_t completed_steps() const override;

  private:
    /* { "責務": "id の剛体の状態を参照として返す", "処理": ["bodies_ を登録順に走査して id が一致する要素を返す"], "引数": { "id": "剛体の識別子" }, "戻り値": { "state": "該当する剛体の状態" }, "副作用": {}, "エラー": { "未登録の id": "std::invalid_argument を投げる" }, "補足": [] } */
    BodyState& body_by_id(std::uint32_t id);

    /* { "責務": "距離拘束を1回解く", "処理": ["範囲外なら逆質量の比で位置を戻し、離れる向きの相対速度を消す"], "引数": { "constraint": "解く拘束" }, "戻り値": {}, "副作用": { "bodies_": "位置と速度を更新する" }, "エラー": {}, "補足": [] } */
    void solve_constraint(const ConstraintDesc& constraint);

    /* { "責務": "1 step の重力・力・接触を適用して進める", "処理": ["力と重力を積んで位置を進め、拘束と接触を反復で解き、pending_force を戻す"], "引数": {}, "戻り値": {}, "副作用": { "bodies_": "状態が進む", "completed_steps_": "1 増える" }, "エラー": {}, "補足": ["semi-implicit Euler を使う"] } */
    void advance_one_step();

    PhysicsWorldConfig config_;
    std::vector<BodyState> bodies_;
    std::vector<ConstraintDesc> constraints_;
    std::uint32_t completed_steps_ = 0;
};

} // namespace kadoka::physics
