#include "kadoka/ant_colony/ant_world.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::ant_colony {

namespace {

// 旋回量の上限（rad/tick）。物理の刻みに対する仮の値 (#324)
constexpr double kMaxTurnPerTick = 0.3;
// 旋回量の絶対上限。急な反転による発散を防ぐ仮の値 (#324)
constexpr double kMaxTurnClamp = 0.5;
// 雑音の旋回への寄与。仮の値 (#324)
constexpr double kNoiseScale = 0.25;
// 探索的な旋回の寄与。仮の値 (#324)
constexpr double kExplorationScale = 0.5;
// フェロモンの蒸発率（1 tick あたり残る割合）。仮の値 (#324)
constexpr double kPheromoneRetention = 0.98;
// 隣接格子への拡散の割合。仮の値 (#324)
constexpr double kPheromoneDiffusion = 0.2;
// フェロモン濃度の上限。仮の値 (#324)
constexpr double kPheromoneCap = 10.0;
// 痕跡フェロモン（channel1）の置く量の比。仮の値 (#324)
constexpr double kTrailDepositRatio = 0.1;
// 感覚点の距離の比（感覚の届く距離に対する）。仮の値 (#324)
constexpr double kSensePointRatio = 0.5;

// 責務: 角度を (-pi, pi] へ直す
double wrap_angle(double angle) {
    const double two_pi = 2.0 * std::acos(-1.0);
    double a = std::fmod(angle + std::acos(-1.0), two_pi);
    if (a < 0.0) {
        a += two_pi;
    }
    return a - std::acos(-1.0);
}

// 責務: 値を範囲へ収める
double clamp_value(double value, double low, double high) {
    return std::max(low, std::min(high, value));
}

// 責務: 行動パラメータの範囲を検査する
// 引数: b は検査する行動パラメータ
// エラー: 範囲外または有限でない値があるとき std::invalid_argument
void check_behavior(const AntBehavior& b) {
    const double unit_fields[] = {b.movement_tendency,     b.acceleration,           b.turning_response,
                                  b.pheromone_sensitivity, b.pheromone_deposit_rate, b.pheromone_type_preference,
                                  b.obstacle_response,     b.exploration_tendency,   b.noise,
                                  b.memory_rate,           b.decision_threshold};
    for (const double v : unit_fields) {
        if (!std::isfinite(v) || v < 0.0 || v > 1.0) {
            throw std::invalid_argument("行動パラメータが [0,1] の外にあります");
        }
    }
    if (!std::isfinite(b.speed) || b.speed <= 0.0) {
        throw std::invalid_argument("speed は正の有限値が必要です");
    }
    if (!std::isfinite(b.sensor_range) || b.sensor_range <= 0.0) {
        throw std::invalid_argument("sensor_range は正の有限値が必要です");
    }
    if (!std::isfinite(b.sensor_angle) || b.sensor_angle < 0.0) {
        throw std::invalid_argument("sensor_angle は0以上の有限値が必要です");
    }
    if (!std::isfinite(b.food_response) || b.food_response < 0.0 || b.food_response > 2.0) {
        throw std::invalid_argument("food_response が [0,2] の外にあります");
    }
    if (!std::isfinite(b.neighbor_attraction) || b.neighbor_attraction < -1.0 || b.neighbor_attraction > 1.0) {
        throw std::invalid_argument("neighbor_attraction が [-1,1] の外にあります");
    }
    if (!std::isfinite(b.inertia) || b.inertia < 0.0 || b.inertia > 0.99) {
        throw std::invalid_argument("inertia が [0,0.99] の外にあります");
    }
    for (const double g : b.food_channel_gain) {
        if (!std::isfinite(g) || g < 0.0 || g > 1.0) {
            throw std::invalid_argument("food_channel_gain が [0,1] の外にあります");
        }
    }
    if (b.ant_count == 0) {
        throw std::invalid_argument("ant_count は1以上が必要です");
    }
}

} // namespace

DeterministicRng::DeterministicRng(std::uint64_t seed) noexcept : state_(seed) {}

std::uint64_t DeterministicRng::next_u64() noexcept {
    // splitmix64。整数演算だけで、処理系に依存しない列を作る。
    state_ += 0x9e3779b97f4a7c15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31U);
}

double DeterministicRng::next_unit() noexcept {
    // 上位53bitを 2^53 で割り、[0,1) の一様な実数にする。
    return static_cast<double>(next_u64() >> 11U) * (1.0 / 9007199254740992.0);
}

double DeterministicRng::next_signed() noexcept {
    return next_unit() * 2.0 - 1.0;
}

AntWorld::AntWorld(WorldSpec spec, std::vector<FoodSite> foods, std::vector<Obstacle> obstacles, AntBehavior behavior,
                   std::uint64_t seed, std::size_t window)
    : spec_(spec), behavior_(behavior), foods_(std::move(foods)), obstacles_(std::move(obstacles)), rng_(seed),
      window_(window) {
    if (foods_.empty()) {
        throw std::invalid_argument("餌が1つもありません");
    }
    if (window_ == 0) {
        throw std::invalid_argument("集計の窓は1tick以上が必要です");
    }
    if (!std::isfinite(spec_.arena_size) || spec_.arena_size <= 0.0 || spec_.pheromone_grid == 0) {
        throw std::invalid_argument("盤面の大きさと格子数は正の値が必要です");
    }
    check_behavior(behavior_);

    // 餌の最大半径。近傍探索の範囲に使う。
    double max_radius = 0.0;
    for (const FoodSite& food : foods_) {
        if (!std::isfinite(food.radius) || food.radius <= 0.0) {
            throw std::invalid_argument("餌の到達判定半径は正の値が必要です");
        }
        max_radius = std::max(max_radius, food.radius);
    }
    max_food_radius_ = max_radius;

    // 初期配置は seed から作る。速度は各アリの初期の向きに speed の半分を与える。
    ants_.resize(behavior_.ant_count);
    for (AntState& ant : ants_) {
        ant.position.x = rng_.next_unit() * spec_.arena_size;
        ant.position.y = rng_.next_unit() * spec_.arena_size;
        const double heading = rng_.next_unit() * 2.0 * std::acos(-1.0);
        ant.velocity.x = std::cos(heading) * behavior_.speed * 0.5;
        ant.velocity.y = std::sin(heading) * behavior_.speed * 0.5;
    }

    pheromone_.assign(2 * spec_.pheromone_grid * spec_.pheromone_grid, 0.0);
    window_history_.assign(window_, std::vector<std::size_t>(foods_.size(), 0));
    build_food_buckets();
}

void AntWorld::build_food_buckets() {
    // 格子の一辺は盤面の 1/16。餌の探索は範囲に応じて隣接格子だけを見る。
    bucket_size_ = spec_.arena_size / static_cast<double>(bucket_side_);
    food_buckets_.assign(bucket_side_ * bucket_side_, {});
    for (std::size_t i = 0; i < foods_.size(); ++i) {
        const auto bx = static_cast<std::size_t>(
            clamp_value(std::floor(foods_[i].position.x / bucket_size_), 0.0, static_cast<double>(bucket_side_ - 1)));
        const auto by = static_cast<std::size_t>(
            clamp_value(std::floor(foods_[i].position.y / bucket_size_), 0.0, static_cast<double>(bucket_side_ - 1)));
        food_buckets_[by * bucket_side_ + bx].push_back(i);
    }
}

std::vector<std::size_t> AntWorld::foods_near(Vec2 point, double radius) const {
    std::vector<std::size_t> result;
    const auto clamp_index = [this](double value) {
        return static_cast<std::size_t>(
            clamp_value(std::floor(value / bucket_size_), 0.0, static_cast<double>(bucket_side_ - 1)));
    };
    const std::size_t x0 = clamp_index(point.x - radius);
    const std::size_t x1 = clamp_index(point.x + radius);
    const std::size_t y0 = clamp_index(point.y - radius);
    const std::size_t y1 = clamp_index(point.y + radius);
    for (std::size_t by = y0; by <= y1; ++by) {
        for (std::size_t bx = x0; bx <= x1; ++bx) {
            for (const std::size_t index : food_buckets_[by * bucket_side_ + bx]) {
                const double dx = foods_[index].position.x - point.x;
                const double dy = foods_[index].position.y - point.y;
                if (std::hypot(dx, dy) <= radius) {
                    result.push_back(index);
                }
            }
        }
    }
    // 格子の走査順に依存しないよう、添字順に並べる。
    std::sort(result.begin(), result.end());
    return result;
}

double AntWorld::food_stimulus(Vec2 point, double range) const {
    double total = 0.0;
    for (const std::size_t index : foods_near(point, range)) {
        const FoodSite& food = foods_[index];
        const double distance = std::hypot(food.position.x - point.x, food.position.y - point.y);
        // 餌の特徴を重みつきで加える。評価値ではなく客観的な特徴だけを使う。
        double intensity = 1.0;
        for (std::size_t k = 0; k < kFoodFeatureCount; ++k) {
            intensity += behavior_.food_channel_gain[k] * food.features[k];
        }
        total += intensity * (1.0 - distance / range);
    }
    return total;
}

std::size_t AntWorld::pheromone_cell(Vec2 point, std::size_t channel) const {
    const std::size_t side = spec_.pheromone_grid;
    const double scale = static_cast<double>(side) / spec_.arena_size;
    const auto gx =
        static_cast<std::size_t>(clamp_value(std::floor(point.x * scale), 0.0, static_cast<double>(side - 1)));
    const auto gy =
        static_cast<std::size_t>(clamp_value(std::floor(point.y * scale), 0.0, static_cast<double>(side - 1)));
    return channel * side * side + gy * side + gx;
}

double AntWorld::pheromone_at(Vec2 point) const {
    const double trail = pheromone_[pheromone_cell(point, 0)];
    const double preferred = pheromone_[pheromone_cell(point, 1)];
    const double pref = behavior_.pheromone_type_preference;
    return (1.0 - pref) * trail + pref * preferred;
}

void AntWorld::step() {
    const std::size_t n = ants_.size();
    const double arena = spec_.arena_size;
    const double range = behavior_.sensor_range;
    const double pi = std::acos(-1.0);

    // 同期更新のため、移動前の位置を別に保存する。
    std::vector<Vec2> old_positions(n);
    for (std::size_t i = 0; i < n; ++i) {
        old_positions[i] = ants_[i].position;
    }

    std::vector<bool> found(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        AntState& ant = ants_[i];
        const double speed_now = std::hypot(ant.velocity.x, ant.velocity.y);
        // 速度が0のときは乱数で向きを決める。
        const double heading =
            speed_now > 1e-12 ? std::atan2(ant.velocity.y, ant.velocity.x) : rng_.next_unit() * 2.0 * pi;

        // 左・中央・右の3方向を感じ取る。
        const double dirs[3] = {heading + behavior_.sensor_angle, heading, heading - behavior_.sensor_angle};
        double sensed[3] = {0.0, 0.0, 0.0};
        for (int d = 0; d < 3; ++d) {
            const double reach = range * kSensePointRatio;
            const Vec2 point{ant.position.x + std::cos(dirs[d]) * reach, ant.position.y + std::sin(dirs[d]) * reach};
            sensed[d] = behavior_.food_response * food_stimulus(point, range) +
                        behavior_.pheromone_sensitivity * pheromone_at(point);
        }

        // 近くの個体の重心への向き。移動前の位置を使う。
        double sum_x = 0.0;
        double sum_y = 0.0;
        std::size_t neighbors = 0;
        for (std::size_t j = 0; j < n; ++j) {
            if (j == i) {
                continue;
            }
            const double dx = old_positions[j].x - old_positions[i].x;
            const double dy = old_positions[j].y - old_positions[i].y;
            if (std::hypot(dx, dy) <= range) {
                sum_x += dx;
                sum_y += dy;
                ++neighbors;
            }
        }
        double neighbor_term = 0.0;
        if (neighbors > 0) {
            const double toward = std::atan2(sum_y, sum_x);
            neighbor_term = behavior_.neighbor_attraction * std::sin(wrap_angle(toward - heading));
        }

        // 旋回量 = 餌と痕跡の左右差 + 近傍 + 探索 + 雑音。直前の旋回は memory_rate で残す。
        const double total_sensed = sensed[0] + sensed[1] + sensed[2];
        double steer = 0.0;
        if (total_sensed > 1e-12) {
            steer = behavior_.turning_response * (sensed[0] - sensed[2]) / total_sensed;
        }
        const double exploration = behavior_.exploration_tendency * rng_.next_signed() * kExplorationScale;
        const double noise = behavior_.noise * rng_.next_signed() * kNoiseScale;
        double turn =
            clamp_value((steer + neighbor_term + exploration + noise) * kMaxTurnPerTick, -kMaxTurnClamp, kMaxTurnClamp);
        turn = behavior_.memory_rate * ant.heading_memory + (1.0 - behavior_.memory_rate) * turn;
        ant.heading_memory = turn;
        const double new_heading = heading + turn;

        // 目標速度は移動の積極性と餌刺激で決まる。慣性で速度を滑らかにする。
        const double food_here = food_stimulus(ant.position, range);
        const double target_speed = behavior_.speed * (0.25 + 0.75 * behavior_.movement_tendency) *
                                    (1.0 + behavior_.acceleration * std::min(1.0, food_here));
        const Vec2 desired{std::cos(new_heading) * target_speed, std::sin(new_heading) * target_speed};
        ant.velocity.x = behavior_.inertia * ant.velocity.x + (1.0 - behavior_.inertia) * desired.x;
        ant.velocity.y = behavior_.inertia * ant.velocity.y + (1.0 - behavior_.inertia) * desired.y;

        ant.position.x += ant.velocity.x * kFixedTimeStep;
        ant.position.y += ant.velocity.y * kFixedTimeStep;

        // 境界で跳ね返す。反発係数は obstacle_response で決まる。
        const double restitution = 1.0 - 0.5 * behavior_.obstacle_response;
        if (ant.position.x < 0.0) {
            ant.position.x = -ant.position.x;
            ant.velocity.x = -ant.velocity.x * restitution;
        } else if (ant.position.x > arena) {
            ant.position.x = 2.0 * arena - ant.position.x;
            ant.velocity.x = -ant.velocity.x * restitution;
        }
        if (ant.position.y < 0.0) {
            ant.position.y = -ant.position.y;
            ant.velocity.y = -ant.velocity.y * restitution;
        } else if (ant.position.y > arena) {
            ant.position.y = 2.0 * arena - ant.position.y;
            ant.velocity.y = -ant.velocity.y * restitution;
        }
        ant.position.x = clamp_value(ant.position.x, 0.0, arena);
        ant.position.y = clamp_value(ant.position.y, 0.0, arena);

        // 障害物の外へ押し出し、法線方向の速度を反発させる。
        for (const Obstacle& obstacle : obstacles_) {
            const double dx = ant.position.x - obstacle.center.x;
            const double dy = ant.position.y - obstacle.center.y;
            const double dist = std::hypot(dx, dy);
            if (dist < obstacle.radius && dist > 1e-12) {
                const double nx = dx / dist;
                const double ny = dy / dist;
                ant.position.x = obstacle.center.x + nx * obstacle.radius;
                ant.position.y = obstacle.center.y + ny * obstacle.radius;
                const double normal_speed = ant.velocity.x * nx + ant.velocity.y * ny;
                if (normal_speed < 0.0) {
                    ant.velocity.x -= (1.0 + restitution) * normal_speed * nx;
                    ant.velocity.y -= (1.0 + restitution) * normal_speed * ny;
                }
            }
        }

        // 到達判定。最も近い餌に入っているかを記録する（フェロモンの種類に使う）。
        for (const std::size_t index : foods_near(ant.position, max_food_radius_)) {
            const FoodSite& food = foods_[index];
            if (std::hypot(food.position.x - ant.position.x, food.position.y - ant.position.y) <= food.radius) {
                found[i] = true;
                break;
            }
        }
    }

    update_pheromone(found);
    record_window();
    ++tick_;
}

void AntWorld::update_pheromone(const std::vector<bool>& found_food) {
    // 餌を見つけたアリは channel0 を、全アリは channel1 の痕跡を置く。
    for (std::size_t i = 0; i < ants_.size(); ++i) {
        const double amount = behavior_.pheromone_deposit_rate;
        if (found_food[i]) {
            pheromone_[pheromone_cell(ants_[i].position, 0)] += amount;
        }
        pheromone_[pheromone_cell(ants_[i].position, 1)] += amount * kTrailDepositRatio;
    }

    // 蒸発の後、4近傍へ拡散させる。端では存在する隣だけで平均する。
    const std::size_t side = spec_.pheromone_grid;
    for (std::size_t channel = 0; channel < 2; ++channel) {
        const std::size_t base = channel * side * side;
        std::vector<double> next(side * side, 0.0);
        for (std::size_t y = 0; y < side; ++y) {
            for (std::size_t x = 0; x < side; ++x) {
                double total = pheromone_[base + y * side + x];
                std::size_t count = 1;
                if (x > 0) {
                    total += pheromone_[base + y * side + x - 1];
                    ++count;
                }
                if (x + 1 < side) {
                    total += pheromone_[base + y * side + x + 1];
                    ++count;
                }
                if (y > 0) {
                    total += pheromone_[base + (y - 1) * side + x];
                    ++count;
                }
                if (y + 1 < side) {
                    total += pheromone_[base + (y + 1) * side + x];
                    ++count;
                }
                const double mean = total / static_cast<double>(count);
                const double current = pheromone_[base + y * side + x];
                const double value = (1.0 - kPheromoneDiffusion) * current + kPheromoneDiffusion * mean;
                next[y * side + x] = clamp_value(value * kPheromoneRetention, 0.0, kPheromoneCap);
            }
        }
        std::copy(next.begin(), next.end(), pheromone_.begin() + static_cast<std::ptrdiff_t>(base));
    }
}

void AntWorld::record_window() {
    window_history_[window_next_] = instantaneous_counts();
    window_next_ = (window_next_ + 1) % window_;
    window_filled_ = std::min(window_filled_ + 1, window_);
}

void AntWorld::run(std::size_t ticks) {
    for (std::size_t i = 0; i < ticks; ++i) {
        step();
    }
}

std::vector<std::size_t> AntWorld::instantaneous_counts() const {
    std::vector<std::size_t> counts(foods_.size(), 0);
    for (const AntState& ant : ants_) {
        // 各アリは最も近い到達範囲内の餌に1つだけ数える。重複は作らない。
        double best = std::numeric_limits<double>::infinity();
        std::size_t best_index = foods_.size();
        for (const std::size_t index : foods_near(ant.position, max_food_radius_)) {
            const FoodSite& food = foods_[index];
            const double dist = std::hypot(food.position.x - ant.position.x, food.position.y - ant.position.y);
            if (dist <= food.radius && (dist < best || (dist == best && index < best_index))) {
                best = dist;
                best_index = index;
            }
        }
        if (best_index < foods_.size()) {
            ++counts[best_index];
        }
    }
    return counts;
}

std::vector<double> AntWorld::window_mean_counts() const {
    std::vector<double> mean(foods_.size(), 0.0);
    if (window_filled_ == 0) {
        return mean;
    }
    for (std::size_t row = 0; row < window_filled_; ++row) {
        for (std::size_t f = 0; f < foods_.size(); ++f) {
            mean[f] += static_cast<double>(window_history_[row][f]);
        }
    }
    for (double& value : mean) {
        value /= static_cast<double>(window_filled_);
    }
    return mean;
}

double AntWorld::leader_share() const {
    const std::vector<double> mean = window_mean_counts();
    double total = 0.0;
    double best = 0.0;
    for (const double value : mean) {
        total += value;
        best = std::max(best, value);
    }
    return total > 0.0 ? best / total : 0.0;
}

bool AntWorld::all_finite() const {
    for (const AntState& ant : ants_) {
        if (!std::isfinite(ant.position.x) || !std::isfinite(ant.position.y) || !std::isfinite(ant.velocity.x) ||
            !std::isfinite(ant.velocity.y)) {
            return false;
        }
    }
    return true;
}

} // namespace kadoka::ant_colony
