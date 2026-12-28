#pragma once

#include "kadoka/physics/physics_decision.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::physics {

/* {
  "責務": { "MoveFeature": "合法手1件を、将棋 Core の型に依存せず物理AIへ渡す" },
  "フィールド": {
    "move_id": "合法手の識別子（呼び出し側が割り当て、一覧内で一意）",
    "appeal": "盤面特徴から求めた魅力度。0以上1以下。求め方は Core 接続側が決める"
  }
} */
struct MoveFeature {
    std::uint32_t move_id = 0;
    double appeal = 0.0;
};

/* {
  "責務": { "PhysicsDecision": "物理AIの決定と、その根拠となる simulation の入出力を保持する" },
  "フィールド": {
    "move_id": "選んだ合法手。どの穴にも物体が入らなければ値なし",
    "world": "使った世界の定義（trace の再現に使う）",
    "observation": "simulation の結果"
  }
} */
struct PhysicsDecision {
    std::optional<std::uint32_t> move_id;
    PhysicsWorldSpec world;
    PhysicsObservation observation;
};

/* {
  "責務": { "PhysicsWorldEncoder": "合法手の一覧を物理世界へ写し、結果から着手を復号する、AIごとの個性の差し替え口" },
  "処理": ["encode で世界を作る", "decode で結果の穴の添字を返す"]
} */
class PhysicsWorldEncoder {
  public:
    virtual ~PhysicsWorldEncoder() = default;

    /* {
      "責務": { "encode": "合法手の一覧から世界の定義を作る" },
      "引数": {
        "moves": "1件以上 kMaxTargets 件以下の合法手",
        "seed": "配置に使う乱数種"
      },
      "戻り値": { "spec": "世界の定義。穴の move_id は合法手の move_id" },
      "エラー": { "std::invalid_argument": "moves が空・多すぎる・move_id が重複・appeal が範囲外" }
    } */
    virtual PhysicsWorldSpec encode(const std::vector<MoveFeature>& moves, std::uint64_t seed) const = 0;

    /* {
      "責務": { "decode": "simulation の結果から穴の添字を選ぶ" },
      "引数": { "observation": "encode した世界の結果" },
      "戻り値": { "index": "選んだ穴の添字、または kNoDecision" }
    } */
    virtual std::size_t decode(const PhysicsObservation& observation) const = 0;
};

/* {
  "責務": { "AntNestEncoder": "#324 アリの巣向け adapter。合法手を餌にし、最も多くアリが集まった餌を選ぶ" },
  "処理": [
    "合法手を move_id 順に並べて seed で並び替え、円周上の餌にする（入力順の偏りを除く）",
    "appeal が高いほど餌の到達半径を大きくする",
    "アリは中央の巣の範囲から出る"
  ],
  "補足": ["フェロモン・繁殖・遺伝は #324 の範囲で、この adapter には含めない"]
} */
class AntNestEncoder final : public PhysicsWorldEncoder {
  public:
    /* {
      "責務": { "encode": "合法手を餌にした世界を作る" },
      "引数": {
        "moves": "合法手",
        "seed": "餌の並びに使う乱数種"
      },
      "戻り値": { "spec": "アリの巣の世界" },
      "エラー": { "std::invalid_argument": "moves が不正" }
    } */
    PhysicsWorldSpec encode(const std::vector<MoveFeature>& moves, std::uint64_t seed) const override;

    /* {
      "責務": { "decode": "集まった質量が最大の餌を選ぶ" },
      "引数": { "observation": "simulation の結果" },
      "戻り値": { "index": "餌の添字、または kNoDecision" }
    } */
    std::size_t decode(const PhysicsObservation& observation) const override;
};

/* {
  "責務": { "BallRollingEncoder": "玉転がし AI の試作。合法手を穴にし、最初に玉が入った穴を選ぶ" },
  "処理": [
    "合法手を seed で並び替えて円周上の穴にする",
    "中央と穴の間に障害物を置き、appeal が低いほど大きくする",
    "appeal の高い穴の側へ盤面を傾ける",
    "玉は中央の範囲へ落とす"
  ]
} */
class BallRollingEncoder final : public PhysicsWorldEncoder {
  public:
    /* {
      "責務": { "encode": "合法手を穴にし、障害物と傾斜を持つ世界を作る" },
      "引数": {
        "moves": "合法手",
        "seed": "穴の並びに使う乱数種"
      },
      "戻り値": { "spec": "玉転がしの世界" },
      "エラー": { "std::invalid_argument": "moves が不正" }
    } */
    PhysicsWorldSpec encode(const std::vector<MoveFeature>& moves, std::uint64_t seed) const override;

    /* {
      "責務": { "decode": "最初に玉が入った穴を選ぶ" },
      "引数": { "observation": "simulation の結果" },
      "戻り値": { "index": "穴の添字、または kNoDecision" }
    } */
    std::size_t decode(const PhysicsObservation& observation) const override;
};

/* {
  "責務": { "choose_first_arrival": "最初に物体が入った穴を選ぶ" },
  "処理": [
    "捕獲のある穴から arrival_time が最小のものを選ぶ",
    "同時刻は move_mass が大きい方、次に添字が小さい方",
    "捕獲が無ければ kNoDecision"
  ],
  "引数": { "observation": "simulation の結果" },
  "戻り値": { "index": "穴の添字、または kNoDecision" },
  "エラー": { "std::invalid_argument": "配列の長さが一致しない、または空" }
} */
std::size_t choose_first_arrival(const PhysicsObservation& observation);

/* {
  "責務": { "decide_move": "encode、simulation、decode を順に行い着手を返す" },
  "処理": ["世界を作る", "backend を reset して run する", "穴の添字を move_id へ戻す"],
  "引数": {
    "encoder": "AI ごとの写像",
    "backend": "simulation の実装",
    "moves": "合法手",
    "budget": "simulation の上限。seed は配置と初期状態の両方に使う"
  },
  "戻り値": { "decision": "着手と根拠" },
  "エラー": { "std::invalid_argument": "moves または budget が不正" }
} */
PhysicsDecision decide_move(const PhysicsWorldEncoder& encoder, PhysicsDecisionBackend& backend,
                            const std::vector<MoveFeature>& moves, const PhysicsBudget& budget);

} // namespace kadoka::physics
