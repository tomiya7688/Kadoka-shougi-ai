#include "kadoka/physics/physics_reference_world.hpp"

#include "kadoka/physics/physics_hash.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::physics {

namespace {

// 床の高さ（m）。床は y = kFloorHeight の無限平面とする（#384 v0 の参照実装は床だけを扱う）
constexpr double kFloorHeight = 0.0;

/* { "責務": "2つのベクトルを足す", "処理": ["成分ごとに加算する"], "引数": { "a": "左辺", "b": "右辺" }, "戻り値": { "sum": "和" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 add(const Vec3& a, const Vec3& b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

/* { "責務": "ベクトルを定数倍する", "処理": ["成分ごとに掛ける"], "引数": { "v": "対象のベクトル", "s": "倍率" }, "戻り値": { "scaled": "定数倍したベクトル" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 scale(const Vec3& v, double s) {
    return Vec3{v.x * s, v.y * s, v.z * s};
}

/* { "責務": "ベクトルが有限かどうかを判定する", "処理": ["各成分を std::isfinite で判定する"], "引数": { "v": "判定するベクトル" }, "戻り値": { "finite": "全成分が有限なら true" }, "副作用": {}, "エラー": {}, "補足": [] } */
bool is_finite_vec(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/* { "責務": "床との接触を解決する（位置の押し戻し、反発、Coulomb 摩擦）", "処理": ["球の最下点が床より下なら、中心を床の上へ戻す", "接近している時は法線方向の速度を反発係数で反転する", "水平速度を摩擦の上限（摩擦係数 × 法線方向の速さ × (1 + 反発係数)）まで減速する"], "引数": { "body": "接触を解決する剛体（位置と速度を書き換える）" }, "戻り値": {}, "副作用": { "body": "位置と速度を更新する" }, "エラー": {}, "補足": ["床の法線は +y 固定とする", "反発と摩擦は速度変化の上限として書き、質量は速度変化に影響しない（impulse / 質量 = 速度変化のため）"] } */
void resolve_floor_contact(PhysicsBodyDesc& body) {
    const double radius = body.shape.radius;
    if (body.position.y >= kFloorHeight + radius) {
        return; // 床に触れていない
    }
    body.position.y = kFloorHeight + radius;
    if (body.linear_velocity.y >= 0.0) {
        return; // 床から離れる向きなので反発しない
    }
    const double normal_speed = -body.linear_velocity.y;
    body.linear_velocity.y = body.restitution * normal_speed;

    // 水平方向の速さを摩擦の上限まで減らす（回転は積分しないため、転がりは扱わない）
    const double tangent_speed = std::hypot(body.linear_velocity.x, body.linear_velocity.z);
    if (tangent_speed > 0.0) {
        const double max_removable = body.friction * (1.0 + body.restitution) * normal_speed;
        const double removed = std::min(tangent_speed, max_removable);
        const double ratio = (tangent_speed - removed) / tangent_speed;
        body.linear_velocity.x *= ratio;
        body.linear_velocity.z *= ratio;
    }
}

} // namespace

/* { "責務": "実行条件を検査して参照実装を作る", "処理": ["validate_config で実行条件を検査する", "backend が kAuto か確認する", "検査に通った条件を保持する"], "引数": { "config": "実行条件" }, "戻り値": {}, "副作用": {}, "エラー": { "不正な実行条件": "std::invalid_argument を投げる", "未対応の backend": "std::invalid_argument を投げる" }, "補足": [] } */
ReferencePhysicsWorld::ReferencePhysicsWorld(PhysicsWorldConfig config) : config_(std::move(config)) {
    const ValidationResult result = validate_config(config_);
    if (!result.ok) {
        throw std::invalid_argument(result.message);
    }
    if (config_.backend != PhysicsBackend::kAuto) {
        // 外部 engine の adapter は #383 の物理エンジン基盤に依存するため、ここでは受け付けない
        throw std::invalid_argument("参照実装は PhysicsBackend::kAuto だけを受け付ける（#383）");
    }
}

/* { "責務": "床と球だけの条件を満たす剛体を登録する", "処理": ["validate_body で剛体を検査する", "mode が dynamic で shape が sphere か確認する", "剛体数の上限と id の重複を確認する", "登録順に末尾へ追加する"], "引数": { "body": "登録する剛体の初期状態" }, "戻り値": {}, "副作用": { "bodies_": "剛体を1つ追加する" }, "エラー": { "不正な剛体": "std::invalid_argument を投げる", "未対応の形状や mode": "std::invalid_argument を投げる", "剛体数の超過": "std::invalid_argument を投げる", "id の重複": "std::invalid_argument を投げる" }, "補足": [] } */
void ReferencePhysicsWorld::add_body(const PhysicsBodyDesc& body) {
    const ValidationResult result = validate_body(body);
    if (!result.ok) {
        throw std::invalid_argument(result.message);
    }
    if (body.mode != BodyMode::kDynamic) {
        throw std::invalid_argument("参照実装は dynamic の剛体だけを扱う（#383）");
    }
    if (body.shape.kind != ShapeKind::kSphere) {
        throw std::invalid_argument("参照実装は sphere だけを扱う（#383）");
    }
    if (bodies_.size() >= kV0MaxBodies) {
        throw std::invalid_argument("剛体数が kV0MaxBodies を超える（#384 予算）");
    }
    for (const BodyState& state : bodies_) {
        if (state.desc.id == body.id) {
            throw std::invalid_argument("剛体の id が重複している");
        }
    }
    bodies_.push_back(BodyState{body, Vec3{}});
}

/* { "責務": "固定 timestep の step を進める", "処理": ["validate_step_input で予算を確認する", "1 step ずつ advance_one_step を呼ぶ"], "引数": { "step_count": "進める step 数（1 以上）" }, "戻り値": {}, "副作用": { "bodies_": "位置と速度が進む", "completed_steps_": "step 数が増える", "pending_force": "力は直後の1 step だけ有効で、その後 0 に戻る" }, "エラー": { "予算超過": "std::invalid_argument を投げる" }, "補足": [] } */
void ReferencePhysicsWorld::step(std::uint32_t step_count) {
    const ValidationResult result = validate_step_input(config_, completed_steps_, step_count);
    if (!result.ok) {
        throw std::invalid_argument(result.message);
    }
    for (std::uint32_t i = 0; i < step_count; ++i) {
        advance_one_step();
    }
}

/* { "責務": "決定論的な状態ハッシュを返す", "処理": ["現在の剛体の状態を集め、config の steps の位置へ completed_steps_ を入れて scene_hash で集約する", "剛体を id の昇順に並べ、次の1 step に効く力を続けて取り込む"], "引数": {}, "戻り値": { "state_hash": "現在状態のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["同じ実行条件と同じ剛体の初期状態なら、登録順に依らず同じ値になる", "config.steps の位置に進んだ step 数を入れるのは、同じ状態でも step 数が違えば値を変えるため", "pending_force を入れるのは、同じ位置・速度でも次の step の結果が変わるため"] } */
std::uint64_t ReferencePhysicsWorld::state_hash() const {
    std::vector<PhysicsBodyDesc> current;
    current.reserve(bodies_.size());
    for (const BodyState& state : bodies_) {
        current.push_back(state.desc);
    }
    PhysicsWorldConfig config = config_;
    config.steps = completed_steps_;

    std::vector<const BodyState*> ordered;
    ordered.reserve(bodies_.size());
    for (const BodyState& state : bodies_) {
        ordered.push_back(&state);
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const BodyState* a, const BodyState* b) { return a->desc.id < b->desc.id; });

    Fnv1a64 hasher;
    hasher.add_u64(scene_hash(config, current));
    for (const BodyState* state : ordered) {
        hasher.add_u64(state->desc.id);
        hasher.add_vec3(state->pending_force);
    }
    return hasher.value();
}

/* { "責務": "次の1 step だけ有効な力を球へ加える", "処理": ["id の剛体を探す", "力が有限か確認する", "pending_force へ加算する"], "引数": { "id": "対象の剛体の識別子", "force": "力（N）" }, "戻り値": {}, "副作用": { "pending_force": "力を加算する" }, "エラー": { "未登録の id": "std::invalid_argument を投げる", "有限でない力": "std::invalid_argument を投げる" }, "補足": [] } */
void ReferencePhysicsWorld::apply_force(std::uint32_t id, const Vec3& force) {
    if (!is_finite_vec(force)) {
        throw std::invalid_argument("力は有限な値でなければならない");
    }
    BodyState& state = body_by_id(id);
    state.pending_force = add(state.pending_force, force);
}

/* { "責務": "球へ impulse を与え、速度を即座に変える", "処理": ["id の剛体を探す", "impulse が有限か確認する", "impulse を質量で割って速度へ加える"], "引数": { "id": "対象の剛体の識別子", "impulse": "力積（N・s）" }, "戻り値": {}, "副作用": { "linear_velocity": "速度を変える" }, "エラー": { "未登録の id": "std::invalid_argument を投げる", "有限でない impulse": "std::invalid_argument を投げる" }, "補足": [] } */
void ReferencePhysicsWorld::apply_impulse(std::uint32_t id, const Vec3& impulse) {
    if (!is_finite_vec(impulse)) {
        throw std::invalid_argument("impulse は有限な値でなければならない");
    }
    BodyState& state = body_by_id(id);
    state.desc.linear_velocity = add(state.desc.linear_velocity, scale(impulse, 1.0 / state.desc.mass));
}

/* { "責務": "現在の世界の状態を id 昇順の snapshot として返す", "処理": ["剛体の位置と速度を複写する", "id の昇順に並べる"], "引数": {}, "戻り値": { "snapshot": "現在の状態" }, "副作用": {}, "エラー": {}, "補足": [] } */
PhysicsSnapshot ReferencePhysicsWorld::snapshot() const {
    PhysicsSnapshot result;
    result.completed_steps = completed_steps_;
    result.bodies.reserve(bodies_.size());
    for (const BodyState& state : bodies_) {
        result.bodies.push_back(BodySnapshot{state.desc.id, state.desc.position, state.desc.linear_velocity});
    }
    std::sort(result.bodies.begin(), result.bodies.end(),
              [](const BodySnapshot& a, const BodySnapshot& b) { return a.id < b.id; });
    return result;
}

/* { "責務": "進んだ step 数を返す", "処理": ["completed_steps_ を返す"], "引数": {}, "戻り値": { "completed_steps": "進んだ step 数" }, "副作用": {}, "エラー": {}, "補足": [] } */
std::uint32_t ReferencePhysicsWorld::completed_steps() const {
    return completed_steps_;
}

/* { "責務": "id の剛体の状態を参照として返す", "処理": ["bodies_ を登録順に走査して id が一致する要素を返す"], "引数": { "id": "剛体の識別子" }, "戻り値": { "state": "該当する剛体の状態" }, "副作用": {}, "エラー": { "未登録の id": "std::invalid_argument を投げる" }, "補足": ["剛体数は kV0MaxBodies 以下なので線形探索で足りる"] } */
ReferencePhysicsWorld::BodyState& ReferencePhysicsWorld::body_by_id(std::uint32_t id) {
    for (BodyState& state : bodies_) {
        if (state.desc.id == id) {
            return state;
        }
    }
    throw std::invalid_argument("未登録の剛体の id");
}

/* { "責務": "1 step の重力・力・接触を適用して進める", "処理": ["各剛体の速度に重力と力による加速度を積む", "位置を新しい速度で進める（semi-implicit Euler）", "床との接触を解決する", "pending_force を 0 に戻す"], "引数": {}, "戻り値": {}, "副作用": { "bodies_": "状態が進む", "completed_steps_": "1 増える" }, "エラー": {}, "補足": ["登録順に処理するが、剛体どうしは相互作用しないので結果は順序に依らない"] } */
void ReferencePhysicsWorld::advance_one_step() {
    const double dt = config_.fixed_dt;
    for (BodyState& state : bodies_) {
        PhysicsBodyDesc& body = state.desc;
        const double inverse_mass = 1.0 / body.mass;
        body.linear_velocity.x += (config_.gravity.x + state.pending_force.x * inverse_mass) * dt;
        body.linear_velocity.y += (config_.gravity.y + state.pending_force.y * inverse_mass) * dt;
        body.linear_velocity.z += (config_.gravity.z + state.pending_force.z * inverse_mass) * dt;
        body.position = add(body.position, scale(body.linear_velocity, dt));
        resolve_floor_contact(body);
        state.pending_force = Vec3{};
    }
    ++completed_steps_;
}

/* { "責務": "参照実装を step_count 回 step(1) で進め、初期状態を含む 1 step ごとの軌跡を返す", "処理": ["step_count が 0 なら拒否する", "初期状態の snapshot を記録する", "step(1) と snapshot を step_count 回繰り返す"], "引数": { "world": "進める参照実装（呼び出し後は進んだ状態になる）", "step_count": "進める step 数（1 以上）" }, "戻り値": { "trajectory": "初期状態を含む軌跡" }, "副作用": { "world": "step_count 分だけ状態が進む" }, "エラー": { "step_count が 0": "std::invalid_argument を投げる", "予算超過": "World の step が std::invalid_argument を投げる" }, "補足": ["軌跡は step(1) の繰り返しで得るため、1 回の step(N) と結果が一致する"] } */
PhysicsTrajectory record_trajectory(ReferencePhysicsWorld& world, std::uint32_t step_count) {
    if (step_count == 0) {
        throw std::invalid_argument("軌跡の step 数は 1 以上が必要");
    }
    PhysicsTrajectory trajectory;
    trajectory.frames.reserve(static_cast<std::size_t>(step_count) + 1);
    trajectory.frames.push_back(world.snapshot());
    for (std::uint32_t i = 0; i < step_count; ++i) {
        world.step(1);
        trajectory.frames.push_back(world.snapshot());
    }
    return trajectory;
}

} // namespace kadoka::physics
