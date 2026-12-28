#include "kadoka/physics/physics_decision.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace kadoka::physics {

namespace {

// 距離の下限。これより近い2点は向きが定まらないため、力や衝突の方向計算を省く
constexpr double kDistanceEpsilon = 1e-12;

// FNV-1a の初期値と素数（64bit版）
constexpr std::uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

/* {
  "責務": { "require_finite": "有限の実数であることを検査する" },
  "処理": ["値が有限かを調べ、有限でなければ例外を送出する"],
  "引数": {
    "value": "検査する値",
    "name": "エラーメッセージに使う項目名"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値が無限大または NaN" }
} */
void require_finite(const double value, const std::string& name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(name + " は有限の値である必要があります");
}

/* {
  "責務": { "validate_spec": "物理世界の定義が、シミュレーションを行える範囲にあるか検査する" },
  "処理": [
    "幅・高さが有限で正であることを確かめる",
    "穴の数が1以上 kMaxTargets 以下であることを確かめる",
    "各穴の座標と捕獲半径を確かめ、move_id の重複が無いことを確かめる",
    "物体数・質量・半径・引力・減衰・反発・初期速度の範囲を確かめる"
  ],
  "引数": { "spec": "検査する世界の定義" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "いずれかの値が範囲外" }
} */
void validate_spec(const PhysicsWorldSpec& spec) {
    require_finite(spec.width, "width");
    require_finite(spec.height, "height");
    if (spec.width <= 0.0 || spec.height <= 0.0)
        throw std::invalid_argument("width と height は 0 より大きい必要があります");
    if (spec.targets.empty() || spec.targets.size() > kMaxTargets)
        throw std::invalid_argument("targets は1件以上 kMaxTargets 件以下である必要があります");
    for (std::size_t i = 0; i < spec.targets.size(); ++i) {
        const PhysicsTarget& target = spec.targets[i];
        require_finite(target.x, "target.x");
        require_finite(target.y, "target.y");
        require_finite(target.capture_radius, "target.capture_radius");
        if (target.x < 0.0 || target.x > spec.width || target.y < 0.0 || target.y > spec.height)
            throw std::invalid_argument("target の座標は世界の内側である必要があります");
        if (target.capture_radius <= 0.0)
            throw std::invalid_argument("target.capture_radius は 0 より大きい必要があります");
        // 同じ move_id の穴は結果を対応付けられないため拒否する
        for (std::size_t j = 0; j < i; ++j) {
            if (spec.targets[j].move_id == target.move_id)
                throw std::invalid_argument("target の move_id は一意である必要があります");
        }
    }
    if (spec.body_count == 0)
        throw std::invalid_argument("body_count は 1 以上である必要があります");
    require_finite(spec.body_mass, "body_mass");
    require_finite(spec.body_radius, "body_radius");
    require_finite(spec.pull_acceleration, "pull_acceleration");
    require_finite(spec.drag, "drag");
    require_finite(spec.restitution, "restitution");
    require_finite(spec.initial_speed, "initial_speed");
    require_finite(spec.gravity_x, "gravity_x");
    require_finite(spec.gravity_y, "gravity_y");
    require_finite(spec.spawn_scale, "spawn_scale");
    if (spec.spawn_scale <= 0.0 || spec.spawn_scale > 1.0) {
        throw std::invalid_argument("spawn_scale は 0 より大きく 1 以下である必要があります");
    }
    if (spec.obstacles.size() > kMaxObstacles) {
        throw std::invalid_argument("obstacles は kMaxObstacles 件以下である必要があります");
    }
    for (const PhysicsObstacle& obstacle : spec.obstacles) {
        require_finite(obstacle.x, "obstacle.x");
        require_finite(obstacle.y, "obstacle.y");
        require_finite(obstacle.radius, "obstacle.radius");
        if (obstacle.x < 0.0 || obstacle.x > spec.width || obstacle.y < 0.0 || obstacle.y > spec.height ||
            obstacle.radius <= 0.0) {
            throw std::invalid_argument("obstacle は世界の内側に中心があり、半径が 0 より大きい必要があります");
        }
    }
    if (spec.body_mass <= 0.0 || spec.body_radius <= 0.0)
        throw std::invalid_argument("body_mass と body_radius は 0 より大きい必要があります");
    if (spec.pull_acceleration < 0.0 || spec.drag < 0.0 || spec.initial_speed < 0.0)
        throw std::invalid_argument("pull_acceleration, drag, initial_speed は 0 以上である必要があります");
    if (spec.restitution < 0.0 || spec.restitution > 1.0)
        throw std::invalid_argument("restitution は 0 以上 1 以下である必要があります");
}

/* {
  "責務": { "next_u64": "splitmix64 で次の64bit乱数を作る（処理系に依存しない決定論的な乱数）" },
  "処理": [
    "状態へ黄金比の定数を加える",
    "ビットを混ぜる定数で撹拌する",
    "撹拌結果を返す"
  ],
  "引数": { "state": "乱数の内部状態。呼び出しごとに更新される" },
  "戻り値": { "value": "次の64bit乱数" },
  "副作用": { "state": "1段進める" }
} */
std::uint64_t next_u64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* {
  "責務": { "unit_interval": "64bit乱数を [0, 1) の実数へ写す" },
  "処理": ["上位53bitを取り出し、2の53乗で割る"],
  "引数": { "bits": "64bit乱数" },
  "戻り値": { "value": "0以上1未満の実数" }
} */
double unit_interval(const std::uint64_t bits) {
    return static_cast<double>(bits >> 11) * 0x1.0p-53;
}

/* {
  "責務": { "mix_into_hash": "64bit値を FNV-1a の状態へ混ぜる" },
  "処理": ["値を XOR で混ぜ、素数を掛ける"],
  "引数": {
    "hash": "現在のハッシュ値",
    "word": "混ぜる64bit値"
  },
  "戻り値": { "hash": "更新後のハッシュ値" }
} */
std::uint64_t mix_into_hash(std::uint64_t hash, const std::uint64_t word) {
    hash ^= word;
    hash *= kFnvPrime;
    return hash;
}

} // namespace

/* {
  "責務": { "validate_budget": "simulation の上限と時間刻みが実行可能か検査する" },
  "処理": [
    "max_steps が1以上であることを確かめる",
    "fixed_dt が0より大きく1以下の有限値であることを確かめる",
    "body_count が max_bodies 以下であることを確かめる"
  ],
  "引数": {
    "budget": "検査する上限",
    "body_count": "世界の物体数"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "上限の値が範囲外、または物体数が上限を超える" }
} */
void validate_budget(const PhysicsBudget& budget, const std::uint32_t body_count) {
    if (budget.max_steps == 0)
        throw std::invalid_argument("max_steps は 1 以上である必要があります");
    require_finite(budget.fixed_dt, "fixed_dt");
    if (budget.fixed_dt <= 0.0 || budget.fixed_dt > 1.0)
        throw std::invalid_argument("fixed_dt は 0 より大きく 1 以下である必要があります");
    if (body_count > budget.max_bodies)
        throw std::invalid_argument("body_count が max_bodies を超えています");
}

/* {
  "責務": { "nearest_target_index": "点から最も近い穴の添字と距離の2乗を求める" },
  "処理": [
    "穴を添字順に調べる",
    "距離の2乗が厳密に小さい穴だけで更新する（同距離は添字の小さい方）"
  ],
  "引数": {
    "spec": "穴を含む世界の定義",
    "x": "点のx座標",
    "y": "点のy座標",
    "distance_sq": "最も近い穴までの距離の2乗の出力先"
  },
  "戻り値": { "index": "最も近い穴の添字" },
  "補足": ["spec.targets は空でないことを呼び出し前に保証している"]
} */
std::size_t nearest_target_index(const PhysicsWorldSpec& spec, const double x, const double y, double& distance_sq) {
    std::size_t best = 0;
    distance_sq = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < spec.targets.size(); ++i) {
        const double dx = spec.targets[i].x - x;
        const double dy = spec.targets[i].y - y;
        const double candidate = dx * dx + dy * dy;
        if (candidate < distance_sq) {
            distance_sq = candidate;
            best = i;
        }
    }
    return best;
}

/* {
  "責務": { "hash_bodies": "ステップ数と全物体の状態を FNV-1a で混ぜる" },
  "処理": ["ステップ数を先頭に混ぜる", "各物体の x, y, vx, vy, impulse, active を bit 表現のまま混ぜる"],
  "引数": {
    "steps": "実行したステップ数",
    "bodies": "全物体の状態"
  },
  "戻り値": { "hash": "状態の64bitハッシュ" }
} */
std::uint64_t hash_bodies(const std::uint64_t steps, const std::vector<PhysicsBody>& bodies) {
    std::uint64_t hash = kFnvOffsetBasis;
    hash = mix_into_hash(hash, steps);
    for (const PhysicsBody& body : bodies) {
        hash = mix_into_hash(hash, std::bit_cast<std::uint64_t>(body.x));
        hash = mix_into_hash(hash, std::bit_cast<std::uint64_t>(body.y));
        hash = mix_into_hash(hash, std::bit_cast<std::uint64_t>(body.vx));
        hash = mix_into_hash(hash, std::bit_cast<std::uint64_t>(body.vy));
        hash = mix_into_hash(hash, std::bit_cast<std::uint64_t>(body.impulse));
        hash = mix_into_hash(hash, body.active ? 1U : 0U);
    }
    return hash;
}

/* {
  "責務": { "PointMassWorld::reset": "世界の定義を検証し、seedから初期状態を作り直す。既存の容量は再利用する" },
  "処理": [
    "specを検証して保存する",
    "splitmix64 で各物体の初期位置と初期速度を決める",
    "穴ごとの集計を初期値へ戻す"
  ],
  "引数": {
    "spec": "世界の定義",
    "seed": "初期配置に使う乱数種"
  },
  "戻り値": {},
  "副作用": { "bodies_・集計配列・steps_・elapsed_": "全体を初期状態へ置き換える" },
  "エラー": { "std::invalid_argument": "spec が範囲外" }
} */
void PointMassWorld::reset(const PhysicsWorldSpec& spec, const std::uint64_t seed) {
    validate_spec(spec);
    spec_ = spec;

    // 初期配置は seed から決まるため、同じ入力なら同じ配置になる
    bodies_.assign(spec.body_count, PhysicsBody{});
    std::uint64_t rng = seed;
    const double offset = 0.5 * (1.0 - spec.spawn_scale);
    for (PhysicsBody& body : bodies_) {
        body.x = (offset + unit_interval(next_u64(rng)) * spec.spawn_scale) * spec.width;
        body.y = (offset + unit_interval(next_u64(rng)) * spec.spawn_scale) * spec.height;
        body.vx = (2.0 * unit_interval(next_u64(rng)) - 1.0) * spec.initial_speed;
        body.vy = (2.0 * unit_interval(next_u64(rng)) - 1.0) * spec.initial_speed;
    }

    const std::size_t target_count = spec.targets.size();
    move_mass_.assign(target_count, 0.0);
    arrival_time_.assign(target_count, std::numeric_limits<double>::infinity());
    collision_impulse_.assign(target_count, 0.0);
    occupancy_.assign(target_count, 0);
    steps_ = 0;
    elapsed_ = 0.0;
}

/* {
  "責務": { "PointMassWorld::step": "固定時間刻み1回分だけ世界を進める" },
  "処理": [
    "各物体を最も近い穴へ引き、減衰させてから位置を更新する",
    "重なった物体同士に反発インパルスを与え、位置を離す",
    "壁で反射させ、世界の内側へ戻す",
    "ステップ数と経過時間を進める",
    "最も近い穴の捕獲半径内に入った物体を捕獲する"
  ],
  "引数": { "fixed_dt": "時間刻み（秒）。0より大きく有限" },
  "戻り値": {},
  "副作用": { "bodies_・集計配列・steps_・elapsed_": "1ステップ分更新する" },
  "補足": [
    "捕獲済みの物体は以後の計算から外れる",
    "壁反射を衝突の後に行うため、ステップの終わりには全物体が世界の内側にある"
  ]
} */
void PointMassWorld::step(const double fixed_dt) {
    const double restitution = spec_.restitution;

    // 1. 引力・減衰・位置更新・壁反射
    for (PhysicsBody& body : bodies_) {
        if (!body.active)
            continue;
        double distance_sq = 0.0;
        const std::size_t k = nearest_target_index(spec_, body.x, body.y, distance_sq);
        const double dx = spec_.targets[k].x - body.x;
        const double dy = spec_.targets[k].y - body.y;
        const double distance = std::sqrt(distance_sq);
        if (distance > kDistanceEpsilon) {
            body.vx += dx / distance * spec_.pull_acceleration * fixed_dt;
            body.vy += dy / distance * spec_.pull_acceleration * fixed_dt;
        }
        // 傾斜（全物体に同じ加速度）
        body.vx += spec_.gravity_x * fixed_dt;
        body.vy += spec_.gravity_y * fixed_dt;
        // 速度の減衰（毎秒の係数を時間刻みへ換算する）
        body.vx -= spec_.drag * body.vx * fixed_dt;
        body.vy -= spec_.drag * body.vy * fixed_dt;
        body.x += body.vx * fixed_dt;
        body.y += body.vy * fixed_dt;
    }

    // 2. 物体同士の衝突（添字の小さい組から順に処理し、結果を決定論的にする）
    const double min_distance = 2.0 * spec_.body_radius;
    const double mass = spec_.body_mass;
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        if (!bodies_[i].active)
            continue;
        for (std::size_t j = i + 1; j < bodies_.size(); ++j) {
            PhysicsBody& a = bodies_[i];
            PhysicsBody& b = bodies_[j];
            if (!b.active)
                continue;
            const double dx = b.x - a.x;
            const double dy = b.y - a.y;
            const double distance = std::sqrt(dx * dx + dy * dy);
            if (distance >= min_distance)
                continue;

            // 向きが定まらない重なりは x 軸方向として扱う
            double nx = 1.0;
            double ny = 0.0;
            if (distance > kDistanceEpsilon) {
                nx = dx / distance;
                ny = dy / distance;
            }

            // 重なりを半分ずつ離す位置補正
            const double overlap = min_distance - distance;
            a.x -= nx * overlap * 0.5;
            a.y -= ny * overlap * 0.5;
            b.x += nx * overlap * 0.5;
            b.y += ny * overlap * 0.5;

            // 近づいている時だけ反発インパルスを与える
            const double normal_speed = (b.vx - a.vx) * nx + (b.vy - a.vy) * ny;
            if (normal_speed < 0.0) {
                const double inverse_mass_sum = 2.0 / mass;
                const double impulse = -(1.0 + restitution) * normal_speed / inverse_mass_sum;
                a.vx -= impulse / mass * nx;
                a.vy -= impulse / mass * ny;
                b.vx += impulse / mass * nx;
                b.vy += impulse / mass * ny;
                a.impulse += impulse;
                b.impulse += impulse;
            }
        }
    }

    // 固定の円形障害物。重なりを押し出し、近づく向きの速度だけを反射する
    for (PhysicsBody& body : bodies_) {
        if (!body.active) {
            continue;
        }
        for (const PhysicsObstacle& obstacle : spec_.obstacles) {
            const double dx = body.x - obstacle.x;
            const double dy = body.y - obstacle.y;
            const double distance = std::sqrt(dx * dx + dy * dy);
            const double limit = obstacle.radius + spec_.body_radius;
            if (distance >= limit) {
                continue;
            }
            const double nx = distance > kDistanceEpsilon ? dx / distance : 1.0;
            const double ny = distance > kDistanceEpsilon ? dy / distance : 0.0;
            body.x = obstacle.x + nx * limit;
            body.y = obstacle.y + ny * limit;
            const double normal_speed = body.vx * nx + body.vy * ny;
            if (normal_speed < 0.0) {
                const double change = -(1.0 + restitution) * normal_speed;
                body.vx += change * nx;
                body.vy += change * ny;
                body.impulse += mass * change;
            }
        }
    }

    // 3. 壁反射（位置補正の後でも世界の内側へ戻す）
    for (PhysicsBody& body : bodies_) {
        if (!body.active)
            continue;
        if (body.x < 0.0) {
            body.x = -body.x;
            body.vx = -body.vx * restitution;
        } else if (body.x > spec_.width) {
            body.x = 2.0 * spec_.width - body.x;
            body.vx = -body.vx * restitution;
        }
        if (body.y < 0.0) {
            body.y = -body.y;
            body.vy = -body.vy * restitution;
        } else if (body.y > spec_.height) {
            body.y = 2.0 * spec_.height - body.y;
            body.vy = -body.vy * restitution;
        }
        // 極端な速度で反射後も外へ出た場合の最終保護
        body.x = std::clamp(body.x, 0.0, spec_.width);
        body.y = std::clamp(body.y, 0.0, spec_.height);
    }

    // 4. ステップ数と経過時間を進める（捕獲時刻はこの値を使う）
    ++steps_;
    elapsed_ = static_cast<double>(steps_) * fixed_dt;

    // 5. 捕獲（最も近い穴の捕獲半径内に入った物体を取り除き、穴ごとに集計する）
    for (PhysicsBody& body : bodies_) {
        if (!body.active)
            continue;
        double distance_sq = 0.0;
        const std::size_t k = nearest_target_index(spec_, body.x, body.y, distance_sq);
        const double radius = spec_.targets[k].capture_radius;
        if (distance_sq > radius * radius)
            continue;
        body.active = false;
        move_mass_[k] += mass;
        if (occupancy_[k] == 0)
            arrival_time_[k] = elapsed_;
        ++occupancy_[k];
        collision_impulse_[k] += body.impulse;
    }
}

/* {
  "責務": { "PointMassWorld::all_absorbed": "全物体が捕獲済みかを返す" },
  "処理": ["active の物体が1つも無いかを調べる"],
  "引数": {},
  "戻り値": { "absorbed": "全物体が捕獲済みなら true" }
} */
bool PointMassWorld::all_absorbed() const {
    return std::none_of(bodies_.begin(), bodies_.end(), [](const PhysicsBody& body) { return body.active; });
}

/* {
  "責務": { "PointMassWorld::state_hash": "全物体の状態から replay 検査用の64bitハッシュを求める" },
  "処理": [
    "ステップ数を先頭に混ぜる",
    "各物体の x, y, vx, vy, impulse, active を bit 表現のまま混ぜる"
  ],
  "引数": {},
  "戻り値": { "hash": "状態の64bitハッシュ" },
  "補足": ["同じ実行環境の同じビルドで同じ入力なら同じ値になる"]
} */
std::uint64_t PointMassWorld::state_hash() const {
    return hash_bodies(steps_, bodies_);
}

/* {
  "責務": { "PointMassWorld::observation": "現在の集計と状態ハッシュを PhysicsObservation として返す" },
  "処理": [
    "穴ごとの集計配列をコピーする",
    "ステップ数・経過時間・状態ハッシュを添える"
  ],
  "引数": {},
  "戻り値": { "observation": "現在までの結果" }
} */
PhysicsObservation PointMassWorld::observation() const {
    PhysicsObservation result;
    result.move_mass = move_mass_;
    result.arrival_time = arrival_time_;
    result.collision_impulse = collision_impulse_;
    result.occupancy = occupancy_;
    result.steps = steps_;
    result.elapsed_time = elapsed_;
    result.state_hash = state_hash();
    return result;
}

/* {
  "責務": { "PointMassWorld::bodies": "物体の状態を読み取り専用で返す（検査用）" },
  "処理": ["bodies_ への参照を返す"],
  "引数": {},
  "戻り値": { "bodies": "全物体の状態" }
} */
const std::vector<PhysicsBody>& PointMassWorld::bodies() const {
    return bodies_;
}

/* {
  "責務": { "PointMassWorld::steps": "実行したステップ数を返す" },
  "処理": ["steps_ を返す"],
  "引数": {},
  "戻り値": { "steps": "実行したステップ数" }
} */
std::uint64_t PointMassWorld::steps() const {
    return steps_;
}

/* {
  "責務": { "PointMassBackend::reset": "世界の定義と seed を登録し、run の前提を整える" },
  "処理": [
    "登録済みの状態を未準備へ戻す",
    "world を一度 reset して定義を検証する",
    "定義と seed を保存し、準備済みにする"
  ],
  "引数": {
    "spec": "世界の定義",
    "seed": "初期配置に使う乱数種"
  },
  "戻り値": {},
  "副作用": { "spec_・seed_・ready_・world_": "登録内容に置き換える" },
  "エラー": { "std::invalid_argument": "spec が不正（その場合は未準備のまま）" }
} */
void PointMassBackend::reset(const PhysicsWorldSpec& spec, const std::uint64_t seed) {
    ready_ = false;
    world_.reset(spec, seed);
    spec_ = spec;
    seed_ = seed;
    ready_ = true;
}

/* {
  "責務": { "PointMassBackend::run": "登録済みの世界を budget の上限まで simulation し、結果を返す" },
  "処理": [
    "reset 済みかを調べる",
    "budget を検証し、seed が登録値と一致するか確かめる",
    "world を登録内容で作り直す（容量は再利用する）",
    "全捕獲または max_steps に達するまで step を繰り返す",
    "observation を返す"
  ],
  "引数": { "budget": "simulation の上限と時間刻み" },
  "戻り値": { "observation": "穴ごとの結果と状態ハッシュ" },
  "エラー": {
    "std::logic_error": "reset の前に呼ばれた",
    "std::invalid_argument": "budget が不正、seed が一致しない、または body_count が max_bodies を超える"
  },
  "補足": ["何度呼んでも reset 直後の状態から始まるため、同じ入力なら同じ結果になる"]
} */
PhysicsObservation PointMassBackend::run(const PhysicsBudget& budget) {
    if (!ready_)
        throw std::logic_error("reset の前に run が呼ばれました");
    validate_budget(budget, spec_.body_count);
    if (budget.seed != seed_)
        throw std::invalid_argument("budget.seed が reset の seed と一致しません");

    world_.reset(spec_, seed_);
    for (std::uint32_t s = 0; s < budget.max_steps && !world_.all_absorbed(); ++s)
        world_.step(budget.fixed_dt);
    return world_.observation();
}

} // namespace kadoka::physics
