#pragma once

// {
//   責務: [合法手ごとに物理世界を進めて手を選ぶ Physics AI の共通部分（SceneEncoder・Evaluator・選択）と、衝突型の実装を提供する],
//   依存: [physics_contract] [kadoka_shogi_core（合法手生成）]
// }

#include "kadoka/physics/physics_contract.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::physics {

/* { "責務": { "PhysicsScene": "1つの候補手を表す物理世界の初期状態を保持する" }, "フィールド": { "config": "実行条件", "bodies": "剛体", "constraints": "拘束", "probe_id": "評価器が追う剛体の識別子", "target": "評価器が使う目標点（m）" } } */
struct PhysicsScene {
    PhysicsWorldConfig config;
    std::vector<PhysicsBodyDesc> bodies;
    std::vector<ConstraintDesc> constraints;
    std::uint32_t probe_id = 0;
    Vec3 target;
};

/* { "責務": { "PhysicsSceneEncoder": "局面と合法手を物理シーンへ写す差し替え口" } } */
class PhysicsSceneEncoder {
  public:
    /* { "責務": "派生クラスを正しく解放する", "処理": ["何もしない"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
    virtual ~PhysicsSceneEncoder() = default;

    /* { "責務": "候補手の物理シーンを作る", "処理": ["実装が局面と手を写像する"], "引数": { "position": "着手前の局面", "move": "合法手" }, "戻り値": { "scene": "物理シーン" }, "副作用": {}, "エラー": {}, "補足": ["同じ入力には同じシーンを返す"] } */
    virtual PhysicsScene encode(const kadoka::shogi::Position& position, const kadoka::shogi::Move& move) const = 0;

    /* { "責務": "写像の版を返す", "処理": ["版の文字列を返す"], "引数": {}, "戻り値": { "version": "版" }, "副作用": {}, "エラー": {}, "補足": [] } */
    virtual std::string version() const = 0;
};

/* { "責務": { "PhysicsEvaluator": "軌跡から候補の得点を出す差し替え口" } } */
class PhysicsEvaluator {
  public:
    /* { "責務": "派生クラスを正しく解放する", "処理": ["何もしない"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
    virtual ~PhysicsEvaluator() = default;

    /* { "責務": "軌跡を得点にする", "処理": ["実装が軌跡を評価する"], "引数": { "scene": "初期シーン", "trajectory": "軌跡" }, "戻り値": { "score": "大きいほど良い得点" }, "副作用": {}, "エラー": {}, "補足": [] } */
    virtual double evaluate(const PhysicsScene& scene, const PhysicsTrajectory& trajectory) const = 0;

    /* { "責務": "評価器の版を返す", "処理": ["版の文字列を返す"], "引数": {}, "戻り値": { "version": "版" }, "副作用": {}, "エラー": {}, "補足": [] } */
    virtual std::string version() const = 0;
};

/* { "責務": { "PhysicsCandidate": "候補手1つの物理の結果を保持する" }, "フィールド": { "move": "合法手", "score": "得点", "state_hash": "最終状態のハッシュ", "body_count": "剛体数", "steps": "step 数" } } */
struct PhysicsCandidate {
    kadoka::shogi::Move move;
    double score = 0.0;
    std::uint64_t state_hash = 0;
    std::size_t body_count = 0;
    std::uint32_t steps = 0;
};

/* { "責務": { "PhysicsSelection": "選んだ手と候補ごとの記録を保持する" }, "フィールド": { "move": "選んだ手。合法手が無ければ空", "candidates": "合法手の列挙順の記録", "identity": "写像と評価器の版" } } */
struct PhysicsSelection {
    std::optional<kadoka::shogi::Move> move;
    std::vector<PhysicsCandidate> candidates;
    std::string identity;
};

/* { "責務": "全合法手を物理世界で試し、得点が最大の手を選ぶ", "処理": ["Core の合法手を列挙する", "手ごとにシーンを作り、参照実装で config.steps まで進めて評価する", "最大の得点の手を選び、同点は列挙順で先の手にする"], "引数": { "position": "局面", "encoder": "写像", "evaluator": "評価器" }, "戻り値": { "selection": "選択と記録" }, "副作用": {}, "エラー": { "不正なシーン": "std::invalid_argument を投げる" }, "補足": ["将棋の規則は Core が決め、物理は合法手の中から選ぶだけ（#384）"] } */
PhysicsSelection select_physics_move(const kadoka::shogi::Position& position, const PhysicsSceneEncoder& encoder,
                                     const PhysicsEvaluator& evaluator);

/* { "責務": { "CollisionSceneEncoder": "着手後の駒を静的な球の障害物にし、動かした駒の升から相手玉へ球を打ち出すシーンを作る" } } */
class CollisionSceneEncoder final : public PhysicsSceneEncoder {
  public:
    /* { "責務": "衝突型のシーンを作る", "処理": ["着手後の局面の駒を置き、移動先から相手玉の升へ向かう球を作る"], "引数": { "position": "着手前の局面", "move": "合法手" }, "戻り値": { "scene": "物理シーン" }, "副作用": {}, "エラー": {}, "補足": ["相手玉が無い局面は盤の中央を目標にする"] } */
    PhysicsScene encode(const kadoka::shogi::Position& position, const kadoka::shogi::Move& move) const override;

    /* { "責務": "写像の版を返す", "処理": ["固定の版を返す"], "引数": {}, "戻り値": { "version": "版" }, "副作用": {}, "エラー": {}, "補足": [] } */
    std::string version() const override;
};

/* { "責務": { "NearestApproachEvaluator": "追う球が目標へ最も近づいた水平距離を得点にする" } } */
class NearestApproachEvaluator final : public PhysicsEvaluator {
  public:
    /* { "責務": "最接近距離を得点にする", "処理": ["全 frame の水平距離の最小値を符号反転して返す"], "引数": { "scene": "初期シーン", "trajectory": "軌跡" }, "戻り値": { "score": "最接近距離の符号反転" }, "副作用": {}, "エラー": { "追う剛体が無い": "std::invalid_argument を投げる" }, "補足": [] } */
    double evaluate(const PhysicsScene& scene, const PhysicsTrajectory& trajectory) const override;

    /* { "責務": "評価器の版を返す", "処理": ["固定の版を返す"], "引数": {}, "戻り値": { "version": "版" }, "副作用": {}, "エラー": {}, "補足": [] } */
    std::string version() const override;
};

} // namespace kadoka::physics
