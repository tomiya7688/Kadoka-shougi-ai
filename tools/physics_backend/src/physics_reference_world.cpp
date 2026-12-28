#include "kadoka/physics/physics_reference_world.hpp"

#include "kadoka/physics/physics_collision.hpp"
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

// 1 step の拘束と接触の反復回数（#384 本文に記載なし。積み重ねが沈まない最小限の回数にする）
constexpr int kSolverIterations = 8; // (#384)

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

/* { "責務": "2つのベクトルの差を返す", "処理": ["成分ごとに引く"], "引数": { "a": "左辺", "b": "右辺" }, "戻り値": { "difference": "a - b" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 subtract(const Vec3& a, const Vec3& b) {
    return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

/* { "責務": "内積を返す", "処理": ["成分の積を足す"], "引数": { "a": "左辺", "b": "右辺" }, "戻り値": { "dot": "内積" }, "副作用": {}, "エラー": {}, "補足": [] } */
double dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/* { "責務": "解決に使う逆質量を返す", "処理": ["dynamic は 1/mass、static と kinematic は 0 を返す"], "引数": { "body": "剛体" }, "戻り値": { "inverse_mass": "逆質量" }, "副作用": {}, "エラー": {}, "補足": [] } */
double inverse_mass_of(const PhysicsBodyDesc& body) {
    return body.mode == BodyMode::kDynamic ? 1.0 / body.mass : 0.0;
}

/* { "責務": "2つの剛体の接触を解決する（位置の分離、反発、Coulomb 摩擦）", "処理": ["接触があれば逆質量の比で離す", "接近中なら法線と接線の impulse を与える"], "引数": { "a": "id の小さい剛体", "b": "id の大きい剛体" }, "戻り値": {}, "副作用": { "a と b": "位置と速度を更新する" }, "エラー": {}, "補足": ["反発は大きい方、摩擦は積の平方根で合成する（第一候補 Jolt の既定に合わせる）"] } */
void resolve_body_contact(PhysicsBodyDesc& a, PhysicsBodyDesc& b) {
    const double wa = inverse_mass_of(a);
    const double wb = inverse_mass_of(b);
    const double total = wa + wb;
    if (total == 0.0) {
        return;
    }
    const std::optional<Contact> contact = find_contact(a, b);
    if (!contact) {
        return;
    }
    const Vec3 n = contact->normal;
    a.position = subtract(a.position, scale(n, contact->depth * wa / total));
    b.position = add(b.position, scale(n, contact->depth * wb / total));
    const Vec3 relative = subtract(b.linear_velocity, a.linear_velocity);
    const double normal_velocity = dot(relative, n);
    if (normal_velocity >= 0.0) {
        return;
    }
    const double impulse = -(1.0 + std::max(a.restitution, b.restitution)) * normal_velocity / total;
    Vec3 change = scale(n, impulse);
    const Vec3 tangent = subtract(relative, scale(n, normal_velocity));
    const double tangent_speed = std::sqrt(dot(tangent, tangent));
    if (tangent_speed > 0.0) {
        const double friction = std::min(tangent_speed / total, std::sqrt(a.friction * b.friction) * impulse);
        change = subtract(change, scale(tangent, friction / tangent_speed));
    }
    a.linear_velocity = subtract(a.linear_velocity, scale(change, wa));
    b.linear_velocity = add(b.linear_velocity, scale(change, wb));
}

/* { "責務": "床との接触を解決する（位置の押し戻し、反発、Coulomb 摩擦）", "処理": ["形状の最下点が床より下なら、中心を床の上へ戻す", "接近している時は法線方向の速度を反発係数で反転する", "水平速度を摩擦の上限（摩擦係数 × 法線方向の速さ × (1 + 反発係数)）まで減速する"], "引数": { "body": "接触を解決する剛体（位置と速度を書き換える）" }, "戻り値": {}, "副作用": { "body": "位置と速度を更新する" }, "エラー": {}, "補足": ["床の法線は +y 固定とする", "反発と摩擦は速度変化の上限として書き、質量は速度変化に影響しない（impulse / 質量 = 速度変化のため）"] } */
void resolve_floor_contact(PhysicsBodyDesc& body) {
    const double extent = vertical_extent(body);
    if (body.position.y >= kFloorHeight + extent) {
        return; // 床に触れていない
    }
    body.position.y = kFloorHeight + extent;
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
ReferencePhysicsWorld::ReferencePhysicsWorld(PhysicsWorldConfig config) : config_(config) {
    const ValidationResult result = validate_config(config_);
    if (!result.ok) {
        throw std::invalid_argument(result.message);
    }
    if (config_.backend != PhysicsBackend::kAuto) {
        // 外部 engine の adapter は #383 の物理エンジン基盤に依存するため、ここでは受け付けない
        throw std::invalid_argument("参照実装は PhysicsBackend::kAuto だけを受け付ける（#383）");
    }
}

/* { "責務": "剛体を検査して id 昇順の位置へ登録する", "処理": ["値・予算・id の重複・static の速度を確認して挿入する"], "引数": { "body": "登録する剛体の初期状態" }, "戻り値": {}, "副作用": { "bodies_": "剛体を1つ追加する" }, "エラー": { "不正な剛体": "std::invalid_argument を投げる" }, "補足": ["id 順に保つことで、登録順に依らず同じ順で接触を解く"] } */
void ReferencePhysicsWorld::add_body(const PhysicsBodyDesc& body) {
    const ValidationResult result = validate_body(body);
    if (!result.ok) {
        throw std::invalid_argument(result.message);
    }
    const Vec3& v = body.linear_velocity;
    if (body.mode == BodyMode::kStatic && (v.x != 0.0 || v.y != 0.0 || v.z != 0.0)) {
        throw std::invalid_argument("static の剛体に速度は指定できない");
    }
    if (bodies_.size() >= kV0MaxBodies) {
        throw std::invalid_argument("剛体数が kV0MaxBodies を超える（#384 予算）");
    }
    const auto position = std::lower_bound(bodies_.begin(), bodies_.end(), body.id,
                                           [](const BodyState& s, std::uint32_t id) { return s.desc.id < id; });
    if (position != bodies_.end() && position->desc.id == body.id) {
        throw std::invalid_argument("剛体の id が重複している");
    }
    bodies_.insert(position, BodyState{body, Vec3{}});
}

/* { "責務": "拘束を検査して id 昇順の位置へ登録する", "処理": ["値・予算・id の重複・剛体の存在・dynamic を含むことを確認する"], "引数": { "constraint": "登録する拘束" }, "戻り値": {}, "副作用": { "constraints_": "拘束を1つ追加する" }, "エラー": { "不正な拘束": "std::invalid_argument を投げる" }, "補足": [] } */
void ReferencePhysicsWorld::add_constraint(const ConstraintDesc& constraint) {
    const ValidationResult result = validate_constraint(constraint);
    if (!result.ok) {
        throw std::invalid_argument(result.message);
    }
    if (constraints_.size() >= kV0MaxConstraints) {
        throw std::invalid_argument("拘束数が kV0MaxConstraints を超える（#384 予算）");
    }
    double total = inverse_mass_of(body_by_id(constraint.body_a).desc);
    if (constraint.body_b) {
        total += inverse_mass_of(body_by_id(*constraint.body_b).desc);
    }
    if (total == 0.0) {
        throw std::invalid_argument("拘束には dynamic の剛体が必要");
    }
    const auto position = std::lower_bound(constraints_.begin(), constraints_.end(), constraint.id,
                                           [](const ConstraintDesc& c, std::uint32_t id) { return c.id < id; });
    if (position != constraints_.end() && position->id == constraint.id) {
        throw std::invalid_argument("拘束の id が重複している");
    }
    constraints_.insert(position, constraint);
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

/* { "責務": "決定論的な状態ハッシュを返す", "処理": ["config の steps の位置へ completed_steps_ を入れて scene_hash で集約する", "未適用の力と拘束を id 順に続けて取り込む"], "引数": {}, "戻り値": { "state_hash": "現在状態のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["同じ実行条件と同じ剛体の初期状態なら、登録順に依らず同じ値になる", "config.steps の位置に進んだ step 数を入れるのは、同じ状態でも step 数が違えば値を変えるため", "pending_force を入れるのは、同じ位置・速度でも次の step の結果が変わるため"] } */
std::uint64_t ReferencePhysicsWorld::state_hash() const {
    std::vector<PhysicsBodyDesc> current;
    current.reserve(bodies_.size());
    for (const BodyState& state : bodies_) {
        current.push_back(state.desc);
    }
    PhysicsWorldConfig config = config_;
    config.steps = completed_steps_;

    Fnv1a64 hasher;
    hasher.add_u64(scene_hash(config, current));
    for (const BodyState& state : bodies_) {
        hasher.add_u64(state.desc.id);
        hasher.add_vec3(state.pending_force);
    }
    for (const ConstraintDesc& constraint : constraints_) {
        hasher.add_u64(constraint.id);
        hasher.add_u64(constraint.body_a);
        hasher.add_u64(constraint.body_b ? 1U + std::uint64_t{*constraint.body_b} : 0U);
        hasher.add_vec3(constraint.anchor);
        hasher.add_double(constraint.min_length);
        hasher.add_double(constraint.max_length);
    }
    return hasher.value();
}

/* { "責務": "次の1 step だけ有効な力を加える", "処理": ["id の剛体を探す", "力が有限か確認する", "pending_force へ加算する"], "引数": { "id": "対象の剛体の識別子", "force": "力（N）" }, "戻り値": {}, "副作用": { "pending_force": "力を加算する" }, "エラー": { "未登録の id": "std::invalid_argument を投げる", "有限でない力": "std::invalid_argument を投げる" }, "補足": [] } */
void ReferencePhysicsWorld::apply_force(std::uint32_t id, const Vec3& force) {
    if (!is_finite_vec(force)) {
        throw std::invalid_argument("力は有限な値でなければならない");
    }
    BodyState& state = body_by_id(id);
    if (state.desc.mode != BodyMode::kDynamic) {
        throw std::invalid_argument("力は dynamic の剛体だけに加えられる");
    }
    state.pending_force = add(state.pending_force, force);
}

/* { "責務": "剛体へ impulse を与え、速度を即座に変える", "処理": ["id の剛体を探す", "impulse が有限か確認する", "impulse を質量で割って速度へ加える"], "引数": { "id": "対象の剛体の識別子", "impulse": "力積（N・s）" }, "戻り値": {}, "副作用": { "linear_velocity": "速度を変える" }, "エラー": { "未登録の id": "std::invalid_argument を投げる", "有限でない impulse": "std::invalid_argument を投げる" }, "補足": [] } */
void ReferencePhysicsWorld::apply_impulse(std::uint32_t id, const Vec3& impulse) {
    if (!is_finite_vec(impulse)) {
        throw std::invalid_argument("impulse は有限な値でなければならない");
    }
    BodyState& state = body_by_id(id);
    if (state.desc.mode != BodyMode::kDynamic) {
        throw std::invalid_argument("impulse は dynamic の剛体だけに加えられる");
    }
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

/* { "責務": "距離拘束を1回解く", "処理": ["範囲外の距離を逆質量の比で戻し、範囲を外れる向きの相対速度を消す"], "引数": { "constraint": "解く拘束" }, "戻り値": {}, "副作用": { "bodies_": "位置と速度を更新する" }, "エラー": {}, "補足": ["固定点は質量無限大の相手として扱う", "中心が重なる時は +y 方向へ分ける"] } */
void ReferencePhysicsWorld::solve_constraint(const ConstraintDesc& constraint) {
    PhysicsBodyDesc& a = body_by_id(constraint.body_a).desc;
    PhysicsBodyDesc* b = constraint.body_b ? &body_by_id(*constraint.body_b).desc : nullptr;
    const double wa = inverse_mass_of(a);
    const double wb = b != nullptr ? inverse_mass_of(*b) : 0.0;
    const Vec3 delta = subtract(b != nullptr ? b->position : constraint.anchor, a.position);
    const double distance = std::sqrt(dot(delta, delta));
    const double target = std::clamp(distance, constraint.min_length, constraint.max_length);
    if (distance == target) {
        return;
    }
    const Vec3 n = distance > 0.0 ? scale(delta, 1.0 / distance) : Vec3{0.0, 1.0, 0.0};
    const double error = distance - target;
    a.position = add(a.position, scale(n, error * wa / (wa + wb)));
    if (b != nullptr) {
        b->position = subtract(b->position, scale(n, error * wb / (wa + wb)));
    }
    const Vec3 velocity_b = b != nullptr ? b->linear_velocity : Vec3{};
    const double normal_velocity = dot(subtract(velocity_b, a.linear_velocity), n);
    if (normal_velocity * error <= 0.0) {
        return; // 範囲へ戻る向きの速度は残す
    }
    const double impulse = normal_velocity / (wa + wb);
    a.linear_velocity = add(a.linear_velocity, scale(n, impulse * wa));
    if (b != nullptr) {
        b->linear_velocity = subtract(b->linear_velocity, scale(n, impulse * wb));
    }
}

/* { "責務": "1 step の重力・力・拘束・接触を適用して進める", "処理": ["dynamic は重力と力を積み、dynamic と kinematic の位置を進める", "拘束、剛体の組、床の順に id 順で反復して解く", "pending_force を 0 に戻す"], "引数": {}, "戻り値": {}, "副作用": { "bodies_": "状態が進む", "completed_steps_": "1 増える" }, "エラー": {}, "補足": ["semi-implicit Euler を使う", "剛体の組は総当たりで順序を固定する（剛体数は 128 以下）"] } */
void ReferencePhysicsWorld::advance_one_step() {
    const double dt = config_.fixed_dt;
    for (BodyState& state : bodies_) {
        PhysicsBodyDesc& body = state.desc;
        if (body.mode == BodyMode::kStatic) {
            continue;
        }
        if (body.mode == BodyMode::kDynamic) {
            const double inverse_mass = 1.0 / body.mass;
            body.linear_velocity.x += (config_.gravity.x + state.pending_force.x * inverse_mass) * dt;
            body.linear_velocity.y += (config_.gravity.y + state.pending_force.y * inverse_mass) * dt;
            body.linear_velocity.z += (config_.gravity.z + state.pending_force.z * inverse_mass) * dt;
        }
        body.position = add(body.position, scale(body.linear_velocity, dt));
        state.pending_force = Vec3{};
    }
    for (int iteration = 0; iteration < kSolverIterations; ++iteration) {
        for (const ConstraintDesc& constraint : constraints_) {
            solve_constraint(constraint);
        }
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            for (std::size_t j = i + 1; j < bodies_.size(); ++j) {
                resolve_body_contact(bodies_[i].desc, bodies_[j].desc);
            }
        }
        for (BodyState& state : bodies_) {
            if (state.desc.mode == BodyMode::kDynamic) {
                resolve_floor_contact(state.desc);
            }
        }
    }
    ++completed_steps_;
}

} // namespace kadoka::physics
