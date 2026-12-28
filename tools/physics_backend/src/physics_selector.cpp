#include "kadoka/physics/physics_selector.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/physics/physics_reference_world.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::physics {

namespace {

// 衝突型の寸法と初速。1 升を 1 m とし、駒の間（0.3 m）を球（直径 0.4 m）が抜けられない大きさにする（#384）
constexpr double kPieceRadius = 0.35; // (#384)
constexpr double kBallRadius = 0.2;   // (#384)
constexpr double kBallSpeed = 6.0;    // (#384)

/* { "責務": "升の中心の世界座標を返す", "処理": ["筋を x、段を z にする"], "引数": { "file": "筋 1〜9", "rank": "段 1〜9", "height": "y 座標" }, "戻り値": { "position": "世界座標" }, "副作用": {}, "エラー": {}, "補足": [] } */
Vec3 square_position(int file, int rank, double height) {
    return Vec3{static_cast<double>(file), height, static_cast<double>(rank)};
}

} // namespace

/* { "責務": "全合法手を物理世界で試して手を選ぶ", "処理": ["手ごとに写像・検査・simulation・評価を行い、最大の得点を選ぶ"], "引数": { "position": "局面", "encoder": "写像", "evaluator": "評価器" }, "戻り値": { "selection": "選択と記録" }, "副作用": {}, "エラー": { "不正なシーンや得点": "std::invalid_argument を投げる" }, "補足": ["同点は列挙順で先の手にする"] } */
PhysicsSelection select_physics_move(const kadoka::shogi::Position& position, const PhysicsSceneEncoder& encoder,
                                     const PhysicsEvaluator& evaluator) {
    PhysicsSelection selection;
    selection.identity = encoder.version() + "+" + evaluator.version();
    double best = -std::numeric_limits<double>::infinity();
    for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(position)) {
        const PhysicsScene scene = encoder.encode(position, move);
        ReferencePhysicsWorld world(scene.config);
        for (const PhysicsBodyDesc& body : scene.bodies) {
            world.add_body(body);
        }
        for (const ConstraintDesc& constraint : scene.constraints) {
            world.add_constraint(constraint);
        }
        const PhysicsTrajectory trajectory = record_trajectory(world, scene.config.steps);
        const double score = evaluator.evaluate(scene, trajectory);
        if (!std::isfinite(score)) {
            throw std::invalid_argument("評価器の得点は有限でなければならない");
        }
        selection.candidates.push_back(
            PhysicsCandidate{move, score, world.state_hash(), scene.bodies.size(), scene.config.steps});
        if (score > best) {
            best = score;
            selection.move = move;
        }
    }
    return selection;
}

/* { "責務": "衝突型のシーンを作る", "処理": ["相手玉の升を目標にする", "他の駒を静的な球にし、移動先から目標へ球を打ち出す"], "引数": { "position": "着手前の局面", "move": "合法手" }, "戻り値": { "scene": "物理シーン" }, "副作用": {}, "エラー": {}, "補足": ["固定 timestep 1/60 秒・120 step は #384 本文の例に従う"] } */
PhysicsScene CollisionSceneEncoder::encode(const kadoka::shogi::Position& position,
                                           const kadoka::shogi::Move& move) const {
    using kadoka::shogi::Piece;
    using kadoka::shogi::PieceType;
    using kadoka::shogi::Square;
    const kadoka::shogi::Position after = position.after_move(move);
    PhysicsScene scene;
    scene.config.gravity = Vec3{0.0, -9.8, 0.0}; // 標準重力 (#384)
    scene.config.fixed_dt = 1.0 / 60.0;          // (#384)
    scene.config.steps = 120;                    // (#384)
    scene.target = square_position(5, 5, kBallRadius);
    std::uint32_t id = scene.probe_id;
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const Piece& piece = after.at(square);
            if (piece.empty() || (file == move.to.file && rank == move.to.rank)) {
                continue;
            }
            if (piece.type == PieceType::King && piece.color != position.side_to_move()) {
                scene.target = square_position(file, rank, kBallRadius);
                continue;
            }
            PhysicsBodyDesc body;
            body.id = ++id;
            body.shape.radius = kPieceRadius;
            body.position = square_position(file, rank, kPieceRadius);
            body.restitution = 0.8; // (#384)
            body.mode = BodyMode::kStatic;
            scene.bodies.push_back(body);
        }
    }
    PhysicsBodyDesc ball;
    ball.id = scene.probe_id;
    ball.shape.radius = kBallRadius;
    ball.position = square_position(move.to.file, move.to.rank, kBallRadius);
    ball.mass = 1.0;
    ball.restitution = 0.8; // (#384)
    const double dx = scene.target.x - ball.position.x;
    const double dz = scene.target.z - ball.position.z;
    const double distance = std::hypot(dx, dz);
    if (distance > 0.0) {
        ball.linear_velocity = Vec3{kBallSpeed * dx / distance, 0.0, kBallSpeed * dz / distance};
    }
    scene.bodies.push_back(ball);
    return scene;
}

/* { "責務": "衝突型の写像の版を返す", "処理": ["固定の版を返す"], "引数": {}, "戻り値": { "version": "版" }, "副作用": {}, "エラー": {}, "補足": [] } */
std::string CollisionSceneEncoder::version() const {
    return "pure_physics_collision_scene_encoder_v1";
}

/* { "責務": "最接近距離を得点にする", "処理": ["全 frame から追う球を探し、目標との水平距離の最小値を符号反転する"], "引数": { "scene": "初期シーン", "trajectory": "軌跡" }, "戻り値": { "score": "最接近距離の符号反転" }, "副作用": {}, "エラー": { "追う剛体が無い": "std::invalid_argument を投げる" }, "補足": [] } */
double NearestApproachEvaluator::evaluate(const PhysicsScene& scene, const PhysicsTrajectory& trajectory) const {
    double nearest = std::numeric_limits<double>::infinity();
    for (const PhysicsSnapshot& frame : trajectory.frames) {
        for (const BodySnapshot& body : frame.bodies) {
            if (body.id == scene.probe_id) {
                nearest =
                    std::min(nearest, std::hypot(body.position.x - scene.target.x, body.position.z - scene.target.z));
            }
        }
    }
    if (!std::isfinite(nearest)) {
        throw std::invalid_argument("軌跡に追う剛体が無い");
    }
    return -nearest;
}

/* { "責務": "最接近評価器の版を返す", "処理": ["固定の版を返す"], "引数": {}, "戻り値": { "version": "版" }, "副作用": {}, "エラー": {}, "補足": [] } */
std::string NearestApproachEvaluator::version() const {
    return "pure_physics_nearest_approach_evaluator_v1";
}

} // namespace kadoka::physics
