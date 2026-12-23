#include "kadoka/physics_decision/toy_ball_backend.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace kadoka::physics_decision {

namespace {

/* {"責務": "SplitMix64: seed から決定的な乱数列を作る。標準ライブラリの分布に依存しない", "フィールド": {"state_": "内部状態"}, "補足": "処理系が違っても同じ列になるよう、分布変換は自前で行う"} */
class SplitMix64 {
  public:
    /* {"責務": "SplitMix64: 初期 seed を受け取って内部状態を作る", "引数": {"seed": "乱数の seed"}, "戻り値": "なし"} */
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    /* {"責務": "next: 次の 64bit の乱数を返す", "引数": "なし", "戻り値": "64bit の乱数"} */
    std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    /* {"責務": "uniform: [0, 1) の一様な実数を返す", "引数": "なし", "戻り値": "上位53bitから作った [0, 1) の値"} */
    double uniform() {
        return static_cast<double>(next() >> 11) * 0x1.0p-53;
    }

  private:
    std::uint64_t state_;
};

/* {"責務": "hash_mix: 64bit の値を既存のハッシュへ混ぜる", "引数": {"hash": "混ぜる先の値", "value": "混ぜる値"}, "戻り値": "混ぜた後の値", "補足": "boost の hash_combine を64bit用にした形。順序に依存する"} */
std::uint64_t hash_mix(std::uint64_t hash, std::uint64_t value) {
    hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2);
    return hash;
}

/* {"責務": "double_bits: 浮動小数の表現ビットを取り出す（ハッシュの入力に使う）", "引数": {"value": "取り出す値"}, "戻り値": "IEEE 754 の 64bit 表現"} */
std::uint64_t double_bits(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/* {"責務": "kBodyMass: 1つの body の質量（観測の単位）", "補足": "質量は一律1とし、観測の move_mass は吸収した body 数と一致する"} */
constexpr double kBodyMass = 1.0;

} // namespace

/* {"責務": "reset: 世界の設定と seed から初期 body の配置と速度を作る", "処理": "spec を検証し、body ごとに seed 由来の4つの乱数で位置（領域の上部）と水平速度を決める。initial_ の確保済み領域は再利用する", "引数": {"spec": "世界の設定", "seed": "初期配置の seed"}, "戻り値": "なし", "エラー": "spec が不正なら std::invalid_argument"} */
void ToyBallBackend::reset(const PhysicsWorldSpec& spec, std::uint64_t seed) {
    validate_world_spec(spec);
    spec_ = spec;
    seed_ = seed;
    SplitMix64 rng(seed);
    initial_.clear();
    initial_.reserve(spec.body_count);
    for (std::uint32_t i = 0; i < spec.body_count; ++i) {
        // 乱数の取り出し順を固定する（順序が変わると再現性が壊れる）。
        const double u_x = rng.uniform();
        const double u_y = rng.uniform();
        const double u_vx = rng.uniform();
        Body body;
        body.x = spec.width * (0.1 + 0.8 * u_x);
        body.y = spec.height * (0.05 + 0.15 * u_y);
        body.vx = (u_vx - 0.5) * spec.width * 0.1;
        body.vy = 0.0;
        body.alive = true;
        initial_.push_back(body);
    }
    bodies_.reserve(initial_.capacity());
    ready_ = true;
}

/* {"責務": "run: reset の初期状態から budget の範囲で固定刻みに進め、穴ごとの観測を返す", "処理": "初期状態を bodies_ へ複写し、全 body が吸収されるか max_steps に達するまで各ステップを進める。各 body は重力を加え、位置を進め、壁で反射し、穴の半径内に入ったら吸収する", "引数": {"budget": "ステップ数・刻み幅・body 上限・seed"}, "戻り値": "PhysicsObservation（穴の添字順）", "エラー": "reset 前、または budget が不正なら例外"} */
PhysicsObservation ToyBallBackend::run(const PhysicsBudget& budget) {
    if (!ready_) {
        throw std::logic_error("physics: run の前に reset を呼ぶ必要があります");
    }
    validate_for_run(spec_, budget, seed_);

    // 毎回 reset の初期状態から始める。確保済みの領域は再利用する。
    bodies_.assign(initial_.begin(), initial_.end());

    const std::size_t target_count = spec_.targets.size();
    PhysicsObservation obs;
    obs.move_mass.assign(target_count, 0.0);
    obs.arrival_time.assign(target_count, std::numeric_limits<double>::infinity());
    obs.collision_impulse.assign(target_count, 0.0);
    obs.occupancy.assign(target_count, 0.0);

    const double dt = budget.fixed_dt;
    const double gravity = spec_.gravity;
    const double restitution = spec_.restitution;
    const double width = spec_.width;
    const double height = spec_.height;
    std::uint32_t alive_count = spec_.body_count;

    for (std::uint32_t step = 0; step < budget.max_steps && alive_count > 0; ++step) {
        obs.steps = static_cast<std::uint64_t>(step) + 1;
        const double time = static_cast<double>(obs.steps) * dt;
        for (Body& body : bodies_) {
            if (!body.alive) {
                continue;
            }
            // 半陰的な更新: 速度を先に変え、その速度で位置を進める（固定順）。
            body.vy += gravity * dt;
            body.x += body.vx * dt;
            body.y += body.vy * dt;

            // 壁での反射。反射後も領域内に収まるよう、最後に切り詰める。
            if (body.x < 0.0) {
                body.x = -body.x;
                body.vx = -body.vx * restitution;
            } else if (body.x > width) {
                body.x = 2.0 * width - body.x;
                body.vx = -body.vx * restitution;
            }
            if (body.y < 0.0) {
                body.y = -body.y;
                body.vy = -body.vy * restitution;
            } else if (body.y > height) {
                body.y = 2.0 * height - body.y;
                body.vy = -body.vy * restitution;
            }
            body.x = body.x < 0.0 ? 0.0 : (body.x > width ? width : body.x);
            body.y = body.y < 0.0 ? 0.0 : (body.y > height ? height : body.y);

            // 穴の判定は添字の若い順。最初に入った穴で吸収する。
            for (std::size_t j = 0; j < target_count; ++j) {
                const PhysicsTarget& target = spec_.targets[j];
                const double dx = body.x - target.x;
                const double dy = body.y - target.y;
                if (dx * dx + dy * dy <= target.radius * target.radius) {
                    const double speed = std::sqrt(body.vx * body.vx + body.vy * body.vy);
                    obs.occupancy[j] += 1.0;
                    obs.move_mass[j] += kBodyMass;
                    obs.collision_impulse[j] += kBodyMass * speed;
                    if (!std::isfinite(obs.arrival_time[j])) {
                        obs.arrival_time[j] = time;
                    }
                    body.alive = false;
                    --alive_count;
                    break;
                }
            }
        }
    }

    // 再現性の確認用ハッシュ。入力・観測・最終状態の全ビットを固定順に混ぜる。
    std::uint64_t hash = 0;
    hash = hash_mix(hash, seed_);
    hash = hash_mix(hash, obs.steps);
    for (std::size_t j = 0; j < target_count; ++j) {
        hash = hash_mix(hash, double_bits(obs.move_mass[j]));
        hash = hash_mix(hash, double_bits(obs.arrival_time[j]));
        hash = hash_mix(hash, double_bits(obs.collision_impulse[j]));
        hash = hash_mix(hash, double_bits(obs.occupancy[j]));
    }
    for (const Body& body : bodies_) {
        hash = hash_mix(hash, double_bits(body.x));
        hash = hash_mix(hash, double_bits(body.y));
        hash = hash_mix(hash, double_bits(body.vx));
        hash = hash_mix(hash, double_bits(body.vy));
        hash = hash_mix(hash, body.alive ? 1ULL : 0ULL);
    }
    obs.replay_hash = hash;
    return obs;
}

/* {"責務": "body_capacity: body の状態に確保済みの領域の大きさを返す（再利用の確認用）", "引数": "なし", "戻り値": "bodies_ の確保済み容量"} */
std::size_t ToyBallBackend::body_capacity() const {
    return bodies_.capacity();
}

} // namespace kadoka::physics_decision
