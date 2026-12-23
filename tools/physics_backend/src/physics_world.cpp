#include "kadoka/physics_backend/physics_world.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::physics_backend {

namespace {

// 単位長とみなす許容誤差（法線の検証用）。
constexpr double kUnitTolerance = 1e-9;

// {
//   責務: [is_finite: 値が有限（NaNと無限大でない）かを判定する],
//   処理: [1: std::isfinite で判定する],
//   引数: [value: 判定する値],
//   戻り値: [finite: 有限ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_finite(const double value) {
    return std::isfinite(value);
}

// {
//   責務: [is_finite_vec: ベクトルの全成分が有限かを判定する],
//   処理: [1: x, y, z をそれぞれ判定する],
//   引数: [v: 判定するベクトル],
//   戻り値: [finite: 全成分が有限ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_finite_vec(const Vec3& v) {
    return is_finite(v.x) && is_finite(v.y) && is_finite(v.z);
}

// {
//   責務: [add: 2つのベクトルの和を返す],
//   処理: [1: 成分ごとに加算する],
//   引数: [a: 左辺] [b: 右辺],
//   戻り値: [sum: a + b],
//   副作用: [なし],
//   エラー: [なし]
// }
Vec3 add(const Vec3& a, const Vec3& b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

// {
//   責務: [sub: 2つのベクトルの差を返す],
//   処理: [1: 成分ごとに減算する],
//   引数: [a: 左辺] [b: 右辺],
//   戻り値: [diff: a - b],
//   副作用: [なし],
//   エラー: [なし]
// }
Vec3 sub(const Vec3& a, const Vec3& b) {
    return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

// {
//   責務: [scale: ベクトルをスカラー倍する],
//   処理: [1: 各成分に係数を掛ける],
//   引数: [v: 対象のベクトル] [k: 係数],
//   戻り値: [scaled: k 倍したベクトル],
//   副作用: [なし],
//   エラー: [なし]
// }
Vec3 scale(const Vec3& v, const double k) {
    return Vec3{v.x * k, v.y * k, v.z * k};
}

// {
//   責務: [dot: 2つのベクトルの内積を返す],
//   処理: [1: 成分の積を x, y, z の順に足す],
//   引数: [a: 左辺] [b: 右辺],
//   戻り値: [value: 内積],
//   副作用: [なし],
//   エラー: [なし]
// }
double dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// {
//   責務: [cross: 2つのベクトルの外積を返す],
//   処理: [1: 右手系の公式で成分を求める],
//   引数: [a: 左辺] [b: 右辺],
//   戻り値: [product: 外積],
//   副作用: [なし],
//   エラー: [なし]
// }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// {
//   責務: [length: ベクトルの長さを返す],
//   処理: [1: 内積の平方根を求める],
//   引数: [v: 対象のベクトル],
//   戻り値: [len: 長さ],
//   副作用: [なし],
//   エラー: [なし]
// }
double length(const Vec3& v) {
    return std::sqrt(dot(v, v));
}

// {
//   責務: [normalize_quaternion: 四元数を単位長へ正規化する],
//   処理: [1: ノルムを求める] [2: 0なら不正として例外にする] [3: 各成分をノルムで割る],
//   引数: [q: 正規化する四元数],
//   戻り値: [unit: 単位四元数],
//   副作用: [なし],
//   エラー: [ノルムが0または有限でない場合 invalid_argument]
// }
Quaternion normalize_quaternion(const Quaternion& q) {
    const double norm = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (!is_finite(norm) || norm <= 0.0)
        throw std::invalid_argument("四元数のノルムは正の有限値である必要があります");
    return Quaternion{q.w / norm, q.x / norm, q.y / norm, q.z / norm};
}

// {
//   責務: [integrate_orientation: 角速度で向きを1刻み分だけ回す],
//   処理: [1: 角速度を純虚四元数とみなす] [2: q' = q + 0.5 * dt * (ω ⊗ q) を計算する] [3: 単位長へ正規化する],
//   引数: [q: 現在の向き] [omega: 角速度（rad/s）] [dt: 時間刻み（秒）],
//   戻り値: [next: 1刻み後の単位四元数],
//   副作用: [なし],
//   エラー: [なし]
// }
Quaternion integrate_orientation(const Quaternion& q, const Vec3& omega, const double dt) {
    // ω ⊗ q（ω は w=0 の純虚四元数）
    const double dw = -(omega.x * q.x + omega.y * q.y + omega.z * q.z);
    const Vec3 qv{q.x, q.y, q.z};
    const Vec3 dv = add(scale(omega, q.w), cross(omega, qv));
    const double half = 0.5 * dt;
    const Quaternion next{q.w + half * dw, q.x + half * dv.x, q.y + half * dv.y, q.z + half * dv.z};
    return normalize_quaternion(next);
}

// {
//   責務: [canonical: -0.0 を +0.0 へ正規化し、ハッシュ用のビットパターンを安定させる],
//   処理: [1: 値が0なら +0.0 を返す] [2: それ以外は値をそのまま返す],
//   引数: [value: 正規化する値],
//   戻り値: [value: 正規化した値],
//   副作用: [なし],
//   エラー: [なし]
// }
double canonical(const double value) {
    return value == 0.0 ? 0.0 : value;
}

// {
//   責務: [feed_u64: 64bit 値を little endian の8バイトとして FNV-1a に通す],
//   処理: [1: 下位バイトから順に XOR して素数を掛ける],
//   引数: [hash: 現在のハッシュ値] [value: 追加する値],
//   戻り値: [hash: 更新後のハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t feed_u64(std::uint64_t hash, const std::uint64_t value) {
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    for (int i = 0; i < 8; ++i) {
        hash ^= (value >> (8 * i)) & 0xffULL;
        hash *= kPrime;
    }
    return hash;
}

// {
//   責務: [feed_double: 浮動小数のビットパターン（-0 は +0 扱い）をハッシュへ通す],
//   処理: [1: canonical で -0 を正規化する] [2: ビットパターンを64bit整数として feed_u64 へ渡す],
//   引数: [hash: 現在のハッシュ値] [value: 追加する値],
//   戻り値: [hash: 更新後のハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t feed_double(std::uint64_t hash, const double value) {
    return feed_u64(hash, std::bit_cast<std::uint64_t>(canonical(value)));
}

// {
//   責務: [feed_vec: ベクトルの3成分をハッシュへ通す],
//   処理: [1: x, y, z の順に feed_double を呼ぶ],
//   引数: [hash: 現在のハッシュ値] [v: 追加するベクトル],
//   戻り値: [hash: 更新後のハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t feed_vec(std::uint64_t hash, const Vec3& v) {
    return feed_double(feed_double(feed_double(hash, v.x), v.y), v.z);
}

// {
//   責務: [feed_quat: 四元数の4成分をハッシュへ通す],
//   処理: [1: w, x, y, z の順に feed_double を呼ぶ],
//   引数: [hash: 現在のハッシュ値] [q: 追加する四元数],
//   戻り値: [hash: 更新後のハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t feed_quat(std::uint64_t hash, const Quaternion& q) {
    return feed_double(feed_double(feed_double(feed_double(hash, q.w), q.x), q.y), q.z);
}

} // namespace

/*
{
  "責務": { "Body": "内部で保持する1剛体の状態と、力の蓄積を表す" },
  "フィールド": {
    "id": "剛体ID",
    "mode": "静的か動的か",
    "position": "位置",
    "orientation": "向き（単位四元数）",
    "linear_velocity": "並進速度",
    "angular_velocity": "角速度",
    "mass": "質量（動的のみ有効）",
    "inverse_mass": "逆質量（静的は0）",
    "restitution": "反発係数",
    "radius": "球の半径",
    "force": "次の step で消費する力の蓄積"
  }
}
*/
struct PureFixedStepWorld::Body {
    std::uint32_t id = 0;
    BodyMode mode = BodyMode::kDynamic;
    Vec3 position{};
    Quaternion orientation{};
    Vec3 linear_velocity{};
    Vec3 angular_velocity{};
    double mass = 0.0;
    double inverse_mass = 0.0;
    double restitution = 0.0;
    double radius = 0.0;
    Vec3 force{};
};

namespace {

// {
//   責務: [is_valid_restitution: 反発係数が0以上1以下の有限値かを判定する],
//   処理: [1: 有限かを確かめる] [2: 0以上1以下かを確かめる],
//   引数: [value: 判定する反発係数],
//   戻り値: [valid: 有効ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_valid_restitution(const double value) {
    return is_finite(value) && value >= 0.0 && value <= 1.0;
}

// {
//   責務: [require_unit: 法線が単位長であることを検証する],
//   処理: [1: 長さが1からの許容誤差内かを確かめる],
//   引数: [n: 検証する法線],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [単位長でない場合 invalid_argument]
// }
void require_unit(const Vec3& n) {
    if (!is_finite_vec(n) || std::abs(length(n) - 1.0) > kUnitTolerance)
        throw std::invalid_argument("法線は有限な単位ベクトルである必要があります");
}

// {
//   責務: [require_radius: 球の半径が正の有限値かを検証する],
//   処理: [1: 有限かつ正かを確かめる],
//   引数: [radius: 検証する半径],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [半径が正でない、または有限でない場合 invalid_argument]
// }
void require_radius(const double radius) {
    if (!is_finite(radius) || radius <= 0.0)
        throw std::invalid_argument("球の半径は正の有限値である必要があります");
}

} // namespace

// {
//   責務: [IPhysicsWorld::run: step を steps 回呼び、kMaxSteps の予算を守る],
//   処理: [1: steps が kMaxSteps 以下か検証する] [2: step を steps 回呼ぶ],
//   引数: [steps: 進めるステップ数],
//   戻り値: [],
//   副作用: [世界の状態を steps 回分進める],
//   エラー: [steps が kMaxSteps を超える場合 invalid_argument]
// }
void IPhysicsWorld::run(const std::uint64_t steps) {
    if (steps > kMaxSteps)
        throw std::invalid_argument("steps は v0 の予算（kMaxSteps）以下である必要があります");
    for (std::uint64_t i = 0; i < steps; ++i)
        step();
}

// {
//   責務: [PureFixedStepWorld::PureFixedStepWorld: 固定条件を検証して空の世界を作る],
//   処理: [1: fixed_dt が正の有限値か検証する] [2: 重力が有限か検証する] [3: 床があれば法線・反発係数を検証する] [4: 設定を保持する],
//   引数: [config: 固定条件],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正な設定は invalid_argument]
// }
PureFixedStepWorld::PureFixedStepWorld(const WorldConfig& config) : config_(config) {
    if (!is_finite(config.fixed_dt) || config.fixed_dt <= 0.0)
        throw std::invalid_argument("fixed_dt は正の有限値である必要があります");
    if (!is_finite_vec(config.gravity))
        throw std::invalid_argument("重力は有限な値である必要があります");
    if (config.floor) {
        require_unit(config.floor->normal);
        if (!is_finite(config.floor->offset) || !is_valid_restitution(config.floor->restitution))
            throw std::invalid_argument("床の offset と restitution が不正です");
    }
}

// {
//   責務: [PureFixedStepWorld::~PureFixedStepWorld: 剛体配列を破棄する],
//   処理: [1: 既定の破棄処理に任せる],
//   引数: [],
//   戻り値: [],
//   副作用: [剛体一覧を破棄する],
//   エラー: [なし]
// }
PureFixedStepWorld::~PureFixedStepWorld() = default;

// {
//   責務: [PureFixedStepWorld::add_body: 球または静的剛体を、ID昇順を保って登録する],
//   処理: [1: 半径・質量・反発係数・位置・速度・向きを検証する] [2: 剛体数の予算と重複IDを検証する] [3: ID昇順の位置へ挿入する],
//   引数: [desc: 剛体の記述子],
//   戻り値: [id: 登録した剛体ID],
//   副作用: [剛体一覧に1件追加する],
//   エラー: [記述子が不正、重複ID、または剛体数が kMaxBodies を超える場合 invalid_argument]
// }
std::uint32_t PureFixedStepWorld::add_body(const BodyDesc& desc) {
    require_radius(desc.radius);
    if (!is_valid_restitution(desc.restitution))
        throw std::invalid_argument("反発係数は0以上1以下である必要があります");
    if (!is_finite_vec(desc.position) || !is_finite_vec(desc.linear_velocity) || !is_finite_vec(desc.angular_velocity))
        throw std::invalid_argument("剛体の位置と速度は有限である必要があります");
    if (desc.mode == BodyMode::kDynamic) {
        if (!is_finite(desc.mass) || desc.mass <= 0.0)
            throw std::invalid_argument("動的剛体の質量は正の有限値である必要があります");
    } else {
        // 静的剛体は動かないため、速度を持たせない。
        if (length(desc.linear_velocity) != 0.0 || length(desc.angular_velocity) != 0.0)
            throw std::invalid_argument("静的剛体の速度は0である必要があります");
    }
    if (bodies_.size() >= kMaxBodies)
        throw std::invalid_argument("剛体数が v0 の予算（kMaxBodies）を超えています");

    const auto insert_at = std::lower_bound(bodies_.begin(), bodies_.end(), desc.id,
                                            [](const Body& body, const std::uint32_t id) { return body.id < id; });
    if (insert_at != bodies_.end() && insert_at->id == desc.id)
        throw std::invalid_argument("剛体IDが重複しています");

    Body body;
    body.id = desc.id;
    body.mode = desc.mode;
    body.position = desc.position;
    body.orientation = normalize_quaternion(desc.orientation);
    body.linear_velocity = desc.linear_velocity;
    body.angular_velocity = desc.angular_velocity;
    body.restitution = desc.restitution;
    body.radius = desc.radius;
    if (desc.mode == BodyMode::kDynamic) {
        body.mass = desc.mass;
        body.inverse_mass = 1.0 / desc.mass;
    }
    bodies_.insert(insert_at, body);
    return desc.id;
}

// {
//   責務: [PureFixedStepWorld::apply_force: 動的剛体の次ステップ用の力を加算する],
//   処理: [1: IDを探す] [2: 静的剛体でないか確かめる] [3: 力を蓄積へ加算する],
//   引数: [id: 対象剛体ID] [force: 加える力],
//   戻り値: [],
//   副作用: [力の蓄積を変更する],
//   エラー: [未知のID、静的剛体、または非有限の力は invalid_argument]
// }
void PureFixedStepWorld::apply_force(const std::uint32_t id, const Vec3& force) {
    if (!is_finite_vec(force))
        throw std::invalid_argument("力は有限な値である必要があります");
    const auto it = std::lower_bound(bodies_.begin(), bodies_.end(), id,
                                     [](const Body& body, const std::uint32_t value) { return body.id < value; });
    if (it == bodies_.end() || it->id != id)
        throw std::invalid_argument("未知の剛体IDです");
    if (it->mode != BodyMode::kDynamic)
        throw std::invalid_argument("静的剛体には力を加えられません");
    it->force = add(it->force, force);
}

// {
//   責務: [PureFixedStepWorld::apply_impulse: 動的剛体の速度へ衝撃量を加える],
//   処理: [1: IDと動的であることを確かめる] [2: 衝撃量を質量で割って速度へ加える],
//   引数: [id: 対象剛体ID] [impulse: 衝撃量],
//   戻り値: [],
//   副作用: [並進速度を変更する],
//   エラー: [未知のID、静的剛体、または非有限の衝撃量は invalid_argument]
// }
void PureFixedStepWorld::apply_impulse(const std::uint32_t id, const Vec3& impulse) {
    if (!is_finite_vec(impulse))
        throw std::invalid_argument("衝撃量は有限な値である必要があります");
    const auto it = std::lower_bound(bodies_.begin(), bodies_.end(), id,
                                     [](const Body& body, const std::uint32_t value) { return body.id < value; });
    if (it == bodies_.end() || it->id != id)
        throw std::invalid_argument("未知の剛体IDです");
    if (it->mode != BodyMode::kDynamic)
        throw std::invalid_argument("静的剛体には衝撃量を加えられません");
    it->linear_velocity = add(it->linear_velocity, scale(impulse, it->inverse_mass));
}

// {
//   責務: [PureFixedStepWorld::step: 固定時間刻みで1ステップ進め、接触を解決する],
//   処理: [1: 動的剛体の速度を重力と力で更新し力の蓄積を0に戻す] [2: 位置と向きを半陰的オイラーで積分する] [3: 球同士の接触を添字順に解決する] [4: 床との接触を解決する] [5: ステップ数と時間を進める],
//   引数: [],
//   戻り値: [],
//   副作用: [全剛体の状態と step_count_・time_ を変更する],
//   エラー: [なし]
// }
void PureFixedStepWorld::step() {
    const double dt = config_.fixed_dt;

    // 1. 速度の更新（重力と蓄積された力）。
    for (Body& body : bodies_) {
        if (body.mode != BodyMode::kDynamic)
            continue;
        const Vec3 acceleration = add(config_.gravity, scale(body.force, body.inverse_mass));
        body.linear_velocity = add(body.linear_velocity, scale(acceleration, dt));
        body.force = Vec3{};
    }

    // 2. 位置と向きの積分。
    for (Body& body : bodies_) {
        if (body.mode != BodyMode::kDynamic)
            continue;
        body.position = add(body.position, scale(body.linear_velocity, dt));
        body.orientation = integrate_orientation(body.orientation, body.angular_velocity, dt);
    }

    // 3. 球同士の接触（添字 i < j の順）。
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        for (std::size_t j = i + 1; j < bodies_.size(); ++j) {
            Body& a = bodies_[i];
            Body& b = bodies_[j];
            const double inverse_sum = a.inverse_mass + b.inverse_mass;
            // 両方が静的なら解決する対象がない。
            if (inverse_sum <= 0.0)
                continue;
            const ContactResult contact = detect_sphere_sphere(a.position, a.radius, b.position, b.radius);
            if (!contact.touching)
                continue;

            // めり込みを逆質量の比で分けて押し戻す。
            a.position = sub(a.position, scale(contact.normal, contact.depth * a.inverse_mass / inverse_sum));
            b.position = add(b.position, scale(contact.normal, contact.depth * b.inverse_mass / inverse_sum));

            // 接近している時だけ衝撃を与える。反発係数は小さい方を採用する。
            const double relative_normal = dot(sub(b.linear_velocity, a.linear_velocity), contact.normal);
            if (relative_normal < 0.0) {
                const double restitution = std::min(a.restitution, b.restitution);
                const double impulse = -(1.0 + restitution) * relative_normal / inverse_sum;
                a.linear_velocity = sub(a.linear_velocity, scale(contact.normal, impulse * a.inverse_mass));
                b.linear_velocity = add(b.linear_velocity, scale(contact.normal, impulse * b.inverse_mass));
            }
        }
    }

    // 4. 床との接触（動的剛体のみ）。
    if (config_.floor) {
        const FloorDesc& floor = *config_.floor;
        for (Body& body : bodies_) {
            if (body.mode != BodyMode::kDynamic)
                continue;
            const ContactResult contact = detect_sphere_plane(body.position, body.radius, floor.normal, floor.offset);
            if (!contact.touching)
                continue;
            body.position = add(body.position, scale(contact.normal, contact.depth));
            const double normal_speed = dot(body.linear_velocity, contact.normal);
            if (normal_speed < 0.0) {
                const double restitution = std::min(body.restitution, floor.restitution);
                body.linear_velocity =
                    sub(body.linear_velocity, scale(contact.normal, (1.0 + restitution) * normal_speed));
            }
        }
    }

    // 5. 時間の前進。
    ++step_count_;
    time_ += dt;
}

// {
//   責務: [PureFixedStepWorld::snapshot: 剛体ID昇順の状態と経過ステップ数を返す],
//   処理: [1: 剛体の状態を順に写す] [2: ステップ数と時間を添える],
//   引数: [],
//   戻り値: [snapshot: 時点の状態],
//   副作用: [なし],
//   エラー: [なし]
// }
PhysicsSnapshot PureFixedStepWorld::snapshot() const {
    PhysicsSnapshot result;
    result.step_count = step_count_;
    result.time = time_;
    result.bodies.reserve(bodies_.size());
    for (const Body& body : bodies_) {
        BodySnapshot state;
        state.id = body.id;
        state.mode = body.mode;
        state.position = body.position;
        state.orientation = body.orientation;
        state.linear_velocity = body.linear_velocity;
        state.angular_velocity = body.angular_velocity;
        result.bodies.push_back(state);
    }
    return result;
}

// {
//   責務: [PureFixedStepWorld::backend_name: 参照実装の識別名を返す],
//   処理: [1: 固定の識別名を返す],
//   引数: [],
//   戻り値: [name: pure_fixed_step_v0],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string PureFixedStepWorld::backend_name() const {
    return "pure_fixed_step_v0";
}

// {
//   責務: [detect_sphere_sphere: 2つの球の接触を判定する],
//   処理: [1: 半径が正か検証する] [2: 中心間ベクトルと距離を求める] [3: 半径の和と比べる] [4: 距離0なら法線をx軸正方向に固定する],
//   引数: [center_a: 球Aの中心] [radius_a: 球Aの半径] [center_b: 球Bの中心] [radius_b: 球Bの半径],
//   戻り値: [result: 接触判定の結果],
//   副作用: [なし],
//   エラー: [半径が正でない場合 invalid_argument]
// }
ContactResult detect_sphere_sphere(const Vec3& center_a, const double radius_a, const Vec3& center_b,
                                   const double radius_b) {
    require_radius(radius_a);
    require_radius(radius_b);
    const Vec3 delta = sub(center_b, center_a);
    const double distance = length(delta);
    const double reach = radius_a + radius_b;
    ContactResult result;
    if (distance >= reach)
        return result;
    result.touching = true;
    result.depth = reach - distance;
    // 中心が一致する時は法線を決めるため、固定方向を使う。
    result.normal = distance > 0.0 ? scale(delta, 1.0 / distance) : Vec3{1.0, 0.0, 0.0};
    return result;
}

// {
//   責務: [detect_sphere_plane: 球と無限平面の接触を判定する],
//   処理: [1: 半径と法線を検証する] [2: 中心の符号付き距離を求める] [3: 半径と比べてめり込み量を求める],
//   引数: [center: 球の中心] [radius: 球の半径] [plane_normal: 平面の単位法線] [plane_offset: 平面の符号付き距離],
//   戻り値: [result: 接触判定の結果],
//   副作用: [なし],
//   エラー: [半径が正でない、または法線が単位長でない場合 invalid_argument]
// }
ContactResult detect_sphere_plane(const Vec3& center, const double radius, const Vec3& plane_normal,
                                  const double plane_offset) {
    require_radius(radius);
    require_unit(plane_normal);
    // 中心から平面までの符号付き距離（正なら球側）。
    const double signed_distance = dot(plane_normal, center) - plane_offset;
    ContactResult result;
    if (signed_distance >= radius)
        return result;
    result.touching = true;
    result.depth = radius - signed_distance;
    result.normal = plane_normal;
    return result;
}

// {
//   責務: [snapshot_hash: スナップショットを決定論的な64bit FNV-1a ハッシュへ写す],
//   処理: [1: ステップ数と時間を固定順で通す] [2: 剛体ごとに ID・種類・位置・向き・速度を固定順で通す],
//   引数: [snapshot: ハッシュ化する状態],
//   戻り値: [hash: 64bitハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t snapshot_hash(const PhysicsSnapshot& snapshot) {
    constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
    std::uint64_t hash = kOffsetBasis;
    hash = feed_u64(hash, snapshot.step_count);
    hash = feed_double(hash, snapshot.time);
    hash = feed_u64(hash, static_cast<std::uint64_t>(snapshot.bodies.size()));
    for (const BodySnapshot& body : snapshot.bodies) {
        hash = feed_u64(hash, body.id);
        hash = feed_u64(hash, static_cast<std::uint64_t>(body.mode));
        hash = feed_vec(hash, body.position);
        hash = feed_quat(hash, body.orientation);
        hash = feed_vec(hash, body.linear_velocity);
        hash = feed_vec(hash, body.angular_velocity);
    }
    return hash;
}

} // namespace kadoka::physics_backend
