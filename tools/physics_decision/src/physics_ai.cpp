#include "kadoka/physics/physics_ai.hpp"

#include "kadoka/physics/physics_decision_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace kadoka::physics {

namespace {

// 穴を並べる円の半径（正規化座標）
constexpr double kRingRadius = 0.4; // #383 仮の値。実対局の測定で調整する
// 捕獲半径の基準の上限
constexpr double kMaxCaptureBase = 0.04; // #383 仮の値
// アリの数と、巣の範囲の比率
constexpr std::uint32_t kAntCount = 64; // #383 仮の値
constexpr double kNestScale = 0.2;      // #383 仮の値
// 玉の数、落とす範囲の比率、傾斜の強さ、引力、障害物の半径の基準
constexpr std::uint32_t kBallCount = 8;   // #383 仮の値
constexpr double kDropScale = 0.2;        // #383 仮の値
constexpr double kTiltAcceleration = 0.5; // #383 仮の値
constexpr double kBallPull = 0.5;         // #383 仮の値
constexpr double kObstacleBase = 0.04;    // #383 仮の値

/* {
  "責務": { "arrange_moves": "合法手を検査し、move_id 順に並べた後 seed で並び替える" },
  "処理": ["件数と appeal と重複を検査する", "splitmix64 による Fisher-Yates で並び替える"],
  "引数": {
    "moves": "合法手",
    "seed": "乱数種"
  },
  "戻り値": { "ordered": "入力順に依存しない並び" },
  "エラー": { "std::invalid_argument": "件数・appeal・重複が不正" }
} */
std::vector<MoveFeature> arrange_moves(std::vector<MoveFeature> moves, std::uint64_t seed) {
    if (moves.empty() || moves.size() > kMaxTargets) {
        throw std::invalid_argument("moves は1件以上 kMaxTargets 件以下である必要があります");
    }
    for (const MoveFeature& move : moves) {
        if (!(move.appeal >= 0.0 && move.appeal <= 1.0)) {
            throw std::invalid_argument("appeal は 0 以上 1 以下である必要があります");
        }
    }
    std::sort(moves.begin(), moves.end(),
              [](const MoveFeature& a, const MoveFeature& b) { return a.move_id < b.move_id; });
    for (std::size_t i = 1; i < moves.size(); ++i) {
        if (moves[i - 1].move_id == moves[i].move_id) {
            throw std::invalid_argument("move_id は一意である必要があります");
        }
    }
    for (std::size_t i = moves.size() - 1; i > 0; --i) {
        seed += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = seed;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        std::swap(moves[i], moves[(z ^ (z >> 31)) % (i + 1)]);
    }
    return moves;
}

/* {
  "責務": { "make_ring": "並びの順に、円周上の穴を持つ世界を作る" },
  "処理": ["穴の間隔に収まる捕獲半径の基準を求める", "appeal に応じて基準の0.5から1.5倍の半径にする"],
  "引数": { "moves": "並び替え済みの合法手" },
  "戻り値": { "spec": "穴だけを設定した世界" }
} */
PhysicsWorldSpec make_ring(const std::vector<MoveFeature>& moves) {
    PhysicsWorldSpec spec;
    const double step = 2.0 * std::numbers::pi / static_cast<double>(moves.size());
    // 隣の穴と重ならないよう、間隔の 0.3 倍（最大 1.5 倍しても 0.45 倍）を上限にする
    const double base = std::min(kMaxCaptureBase, 0.3 * kRingRadius * step);
    for (std::size_t i = 0; i < moves.size(); ++i) {
        const double angle = step * static_cast<double>(i);
        spec.targets.push_back(PhysicsTarget{moves[i].move_id, 0.5 + kRingRadius * std::cos(angle),
                                             0.5 + kRingRadius * std::sin(angle), base * (0.5 + moves[i].appeal)});
    }
    return spec;
}

} // namespace

PhysicsWorldSpec AntNestEncoder::encode(const std::vector<MoveFeature>& moves, const std::uint64_t seed) const {
    PhysicsWorldSpec spec = make_ring(arrange_moves(moves, seed));
    spec.body_count = kAntCount;
    spec.spawn_scale = kNestScale;
    return spec;
}

std::size_t AntNestEncoder::decode(const PhysicsObservation& observation) const {
    return choose_move_index(observation);
}

PhysicsWorldSpec BallRollingEncoder::encode(const std::vector<MoveFeature>& moves, const std::uint64_t seed) const {
    const std::vector<MoveFeature> ordered = arrange_moves(moves, seed);
    PhysicsWorldSpec spec = make_ring(ordered);
    spec.body_count = kBallCount;
    spec.spawn_scale = kDropScale;
    spec.pull_acceleration = kBallPull;
    const double spacing = std::numbers::pi * kRingRadius / static_cast<double>(ordered.size());
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        const PhysicsTarget& target = spec.targets[i];
        const double weight = ordered[i].appeal / static_cast<double>(ordered.size());
        spec.gravity_x += kTiltAcceleration * weight * (target.x - 0.5) / kRingRadius;
        spec.gravity_y += kTiltAcceleration * weight * (target.y - 0.5) / kRingRadius;
        // 中央から穴への道の途中（6割の位置）に置く。魅力度1なら置かない
        const double radius = std::min(kObstacleBase, 0.4 * spacing) * (1.0 - ordered[i].appeal);
        if (radius > 0.0) {
            spec.obstacles.push_back(
                PhysicsObstacle{0.5 + 0.6 * (target.x - 0.5), 0.5 + 0.6 * (target.y - 0.5), radius});
        }
    }
    return spec;
}

std::size_t BallRollingEncoder::decode(const PhysicsObservation& observation) const {
    return choose_first_arrival(observation);
}

std::size_t choose_first_arrival(const PhysicsObservation& observation) {
    const std::size_t count = observation.arrival_time.size();
    if (count == 0 || observation.move_mass.size() != count) {
        throw std::invalid_argument("arrival_time と move_mass は同じ長さで空でない必要があります");
    }
    std::size_t best = kNoDecision;
    for (std::size_t i = 0; i < count; ++i) {
        if (observation.move_mass[i] <= 0.0) {
            continue;
        }
        if (best == kNoDecision || observation.arrival_time[i] < observation.arrival_time[best] ||
            (observation.arrival_time[i] == observation.arrival_time[best] &&
             observation.move_mass[i] > observation.move_mass[best])) {
            best = i;
        }
    }
    return best;
}

PhysicsDecision decide_move(const PhysicsWorldEncoder& encoder, PhysicsDecisionBackend& backend,
                            const std::vector<MoveFeature>& moves, const PhysicsBudget& budget) {
    PhysicsDecision decision;
    decision.world = encoder.encode(moves, budget.seed);
    backend.reset(decision.world, budget.seed);
    decision.observation = backend.run(budget);
    const std::size_t index = encoder.decode(decision.observation);
    if (index != kNoDecision) {
        decision.move_id = decision.world.targets[index].move_id;
    }
    return decision;
}

} // namespace kadoka::physics
