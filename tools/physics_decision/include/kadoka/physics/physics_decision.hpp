#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace kadoka::physics {

/* {
  "責務": { "PhysicsTarget": "合法手に対応する穴を、物理世界の座標と捕獲半径で表す" },
  "フィールド": {
    "move_id": "対応する合法手の識別子（呼び出し側が割り当て、世界内で一意）",
    "x": "穴のx座標。0以上、世界の幅以下",
    "y": "穴のy座標。0以上、世界の高さ以下",
    "capture_radius": "この距離以内に入った物体を捕獲する半径。0より大きい"
  },
  "補足": ["座標は正規化座標（幅と高さは既定で1）を想定する"]
} */
struct PhysicsTarget {
    std::uint32_t move_id = 0;
    double x = 0.0;
    double y = 0.0;
    double capture_radius = 0.0;
};

/* {
  "責務": { "PhysicsObstacle": "物体が反射する固定の円形障害物を表す" },
  "フィールド": {
    "x": "中心のx座標。0以上、世界の幅以下",
    "y": "中心のy座標。0以上、世界の高さ以下",
    "radius": "半径。0より大きい"
  }
} */
struct PhysicsObstacle {
    double x = 0.0;
    double y = 0.0;
    double radius = 0.0;
};

/* {
  "責務": { "PhysicsWorldSpec": "物理世界の大きさ、穴、物体の物理量を名前付きで保持する" },
  "フィールド": {
    "width": "世界の幅。0より大きい有限値",
    "height": "世界の高さ。0より大きい有限値",
    "targets": "穴の一覧。1件以上、既定上限は kMaxTargets 件（#383）",
    "body_count": "初期配置する物体数。1以上",
    "body_mass": "物体1個の質量。0より大きい",
    "body_radius": "物体の半径。0より大きい。既定値は #383 の正規化座標での桁に合わせた値",
    "pull_acceleration": "最も近い穴へ向かう一定の引力加速度。0以上。既定値は #383 の桁",
    "drag": "速度を減衰させる係数（毎秒）。0以上。既定値は #383 の桁",
    "restitution": "壁と物体同士の衝突での反発係数。0以上1以下。既定値は #383 の桁",
    "initial_speed": "初期速度の成分の最大値。0以上。既定値は0（静止配置）",
    "gravity_x": "全物体に掛かる傾斜の加速度のx成分。既定値は0",
    "gravity_y": "全物体に掛かる傾斜の加速度のy成分。既定値は0",
    "spawn_scale": "初期配置を行う中央の範囲の、世界に対する比率。0より大きく1以下。既定値の1は世界全体",
    "obstacles": "固定の円形障害物。既定は無し。件数の上限は kMaxObstacles 件"
  },
  "補足": [
    "既定値のうち Issue #383 に記した値は、既存の類似実装が無いため正規化座標での桁を選んだ値である",
    "Box2D や Chipmunk2D の型は含めない（engine 非依存の契約）"
  ]
} */
struct PhysicsWorldSpec {
    double width = 1.0;
    double height = 1.0;
    std::vector<PhysicsTarget> targets;
    std::uint32_t body_count = 0;
    double body_mass = 1.0;
    double body_radius = 0.01; // #383 正規化座標（幅1）での物体の桁
    double pull_acceleration = 1.0; // #383 引力の桁。既存の類似実装が無いため正規化座標での桁を選ぶ
    double drag = 1.0;              // #383 毎秒の減衰係数の桁
    double restitution = 0.5; // #383 反発係数の桁
    double initial_speed = 0.0;
    double gravity_x = 0.0;
    double gravity_y = 0.0;
    double spawn_scale = 1.0;
    std::vector<PhysicsObstacle> obstacles;
};

/* {
  "責務": { "PhysicsBudget": "1回のsimulationの上限と時間刻みを名前付きで保持する" },
  "フィールド": {
    "max_steps": "最大ステップ数。1以上。既定値は #383 の benchmark 範囲（30/60/120/300）の中央値",
    "fixed_dt": "固定時間刻み（秒）。0より大きく1以下。既定値は60Hz（#383）",
    "max_bodies": "物体数の上限。body_count 以上が必要。既定値は #383 の benchmark 上限",
    "seed": "初期配置に使う乱数種。PhysicsDecisionBackend::reset に渡した値と一致が必要"
  }
} */
struct PhysicsBudget {
    std::uint32_t max_steps = 120;  // #383 benchmark の 120 ステップ
    double fixed_dt = 1.0 / 60.0;   // #383 60Hz の固定時間刻み
    std::uint32_t max_bodies = 512; // #383 benchmark の最大物体数
    std::uint64_t seed = 0;
};

/* {
  "責務": { "PhysicsObservation": "simulation結果を穴ごとの配列で保持し、replay検査用のハッシュを添える" },
  "フィールド": {
    "move_mass": "穴ごとに捕獲された物体の質量の合計。穴の並び順は PhysicsWorldSpec::targets と一致",
    "arrival_time": "穴ごとに最初の捕獲時刻（秒）。未捕獲の穴は無限大",
    "collision_impulse": "穴ごとに捕獲された物体が受けた衝突インパルスの合計",
    "occupancy": "穴ごとの捕獲数",
    "steps": "実行したステップ数",
    "elapsed_time": "実行した時間（秒）。steps と fixed_dt の積",
    "state_hash": "全物体の最終状態から求めた64bitハッシュ。同じ入力なら同じ値になる"
  },
  "補足": ["Issue #383 の草案の occupancy は、捕獲数として整数で保持する"]
} */
struct PhysicsObservation {
    std::vector<double> move_mass;
    std::vector<double> arrival_time;
    std::vector<double> collision_impulse;
    std::vector<std::uint32_t> occupancy;
    std::uint64_t steps = 0;
    double elapsed_time = 0.0;
    std::uint64_t state_hash = 0;
};

/* {
  "責務": { "PhysicsBody": "1個の物体の位置・速度・捕獲状態を保持する" },
  "フィールド": {
    "x": "位置のx成分",
    "y": "位置のy成分",
    "vx": "速度のx成分",
    "vy": "速度のy成分",
    "impulse": "これまでに受けた衝突インパルスの大きさの合計",
    "active": "まだ捕獲されず世界に残っているか"
  }
} */
struct PhysicsBody {
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    double impulse = 0.0;
    bool active = true;
};

/* {
  "責務": { "validate_budget": "budget の値を検査し、物体数が上限内であることを確かめる" },
  "処理": ["max_steps・fixed_dt・max_bodies を検査する"],
  "引数": {
    "budget": "simulation の上限と時間刻み",
    "body_count": "世界の物体数"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "budget が不正、または body_count が max_bodies を超える" }
} */
void validate_budget(const PhysicsBudget& budget, std::uint32_t body_count);

/* {
  "責務": { "nearest_target_index": "指定の点に最も近い穴の添字と距離の2乗を返す" },
  "処理": ["全ての穴との距離を比べる（同距離は添字の小さい方）"],
  "引数": {
    "spec": "穴を1件以上持つ世界の定義",
    "x": "点のx座標",
    "y": "点のy座標",
    "distance_sq": "出力。選んだ穴までの距離の2乗"
  },
  "戻り値": { "index": "穴の添字" }
} */
std::size_t nearest_target_index(const PhysicsWorldSpec& spec, double x, double y, double& distance_sq);

/* {
  "責務": { "hash_bodies": "ステップ数と全物体の状態から replay 検査用の64bitハッシュを求める" },
  "処理": ["ステップ数と、各物体の状態の bit 表現を FNV-1a で混ぜる"],
  "引数": {
    "steps": "実行したステップ数",
    "bodies": "全物体の状態"
  },
  "戻り値": { "hash": "状態の64bitハッシュ" }
} */
std::uint64_t hash_bodies(std::uint64_t steps, const std::vector<PhysicsBody>& bodies);

/* {
  "責務": { "PointMassWorld": "固定時間刻みで、穴への引力・減衰・壁反射・物体同士の衝突・捕獲を進める軽量な2D世界を提供する" },
  "フィールド": {
    "spec_": "reset で受け取った世界の定義のコピー",
    "bodies_": "物体の状態。reset で容量を再利用する",
    "move_mass_": "穴ごとの捕獲質量",
    "arrival_time_": "穴ごとの最初の捕獲時刻",
    "collision_impulse_": "穴ごとの捕獲物体の衝突インパルス合計",
    "occupancy_": "穴ごとの捕獲数",
    "steps_": "実行したステップ数",
    "elapsed_": "実行した時間（秒）"
  },
  "処理": [
    "reset で定義を検証し、seedから初期配置と初期速度を決める",
    "step で引力・減衰・位置更新・壁反射・衝突・捕獲を、この順に1回ずつ行う",
    "observation で結果と状態ハッシュを返す"
  ],
  "補足": [
    "乱数は splitmix64 を自前で実装し、標準ライブラリの分布を使わない（処理系差を避けるため）",
    "外部の物理ライブラリに依存しない。Box2D 等の比較は未実装（依存: 依存先の選定と license 記録）"
  ]
} */
class PointMassWorld {
  public:
    /* {
      "責務": { "reset": "世界の定義を検証し、seedから初期状態を作り直す。既存の容量は再利用する" },
      "処理": [
        "specを検証する",
        "splitmix64 で各物体の初期位置と初期速度を決める",
        "穴ごとの集計を0に戻す"
      ],
      "引数": {
        "spec": "世界の定義",
        "seed": "初期配置に使う乱数種"
      },
      "戻り値": {},
      "副作用": { "bodies_・集計配列": "全体を初期状態へ置き換える" },
      "エラー": { "std::invalid_argument": "spec の値が範囲外、または穴の move_id が重複する" }
    } */
    void reset(const PhysicsWorldSpec& spec, std::uint64_t seed);

    /* {
      "責務": { "step": "固定時間刻み1回分だけ世界を進める" },
      "処理": [
        "各物体を最も近い穴へ引く（同距離は穴の添字が小さい方）",
        "傾斜を加え、速度に減衰を掛け、位置を更新する",
        "壁で反射し、位置を世界の内側へ戻す",
        "重なった物体同士に反発インパルスを与える（添字の小さい組から順に処理）",
        "固定障害物から押し出して反射する",
        "最も近い穴の捕獲半径内に入った物体を捕獲する"
      ],
      "引数": { "fixed_dt": "時間刻み（秒）。0より大きく有限" },
      "戻り値": {},
      "副作用": { "bodies_・集計配列・steps_・elapsed_": "1ステップ分更新する" },
      "補足": ["捕獲済みの物体は以後の計算から外れる"]
    } */
    void step(double fixed_dt);

    /* {
      "責務": { "all_absorbed": "全物体が捕獲済みかを返す" },
      "処理": ["active の物体が1つも無いかを調べる"],
      "引数": {},
      "戻り値": { "absorbed": "全物体が捕獲済みなら true" }
    } */
    bool all_absorbed() const;

    /* {
      "責務": { "state_hash": "全物体の状態から replay 検査用の64bitハッシュを求める" },
      "処理": [
        "ステップ数を先頭に混ぜる",
        "各物体の x, y, vx, vy, impulse, active を bit 表現のまま FNV-1a で混ぜる"
      ],
      "引数": {},
      "戻り値": { "hash": "状態の64bitハッシュ" }
    } */
    std::uint64_t state_hash() const;

    /* {
      "責務": { "observation": "現在の集計と状態ハッシュを PhysicsObservation として返す" },
      "処理": ["集計配列をコピーする", "steps・elapsed_time・state_hash を添える"],
      "引数": {},
      "戻り値": { "observation": "現在までの結果" }
    } */
    PhysicsObservation observation() const;

    /* {
      "責務": { "bodies": "物体の状態を読み取り専用で返す（検査用）" },
      "処理": ["bodies_ への参照を返す"],
      "引数": {},
      "戻り値": { "bodies": "全物体の状態" }
    } */
    const std::vector<PhysicsBody>& bodies() const;

    /* {
      "責務": { "steps": "実行したステップ数を返す" },
      "処理": ["steps_ を返す"],
      "引数": {},
      "戻り値": { "steps": "実行したステップ数" }
    } */
    std::uint64_t steps() const;

  private:
    PhysicsWorldSpec spec_;
    std::vector<PhysicsBody> bodies_;
    std::vector<double> move_mass_;
    std::vector<double> arrival_time_;
    std::vector<double> collision_impulse_;
    std::vector<std::uint32_t> occupancy_;
    std::uint64_t steps_ = 0;
    double elapsed_ = 0.0;
};

/* {
  "責務": { "PhysicsDecisionBackend": "物理simulationの実装を隠す公開契約。呼び出し側は実装の型を知らずに結果だけを受け取る" },
  "処理": [
    "reset で世界の定義と seed を受け取る",
    "run で budget の上限まで simulation を行い結果を返す"
  ],
  "補足": ["Box2D や Chipmunk2D の型をこの契約へ漏らさない"]
} */
class PhysicsDecisionBackend {
  public:
    virtual ~PhysicsDecisionBackend() = default;

    /* {
      "責務": { "reset": "次の run の対象となる世界の定義と seed を登録する" },
      "引数": {
        "spec": "世界の定義",
        "seed": "初期配置に使う乱数種"
      },
      "戻り値": {},
      "副作用": { "登録済みの世界": "置き換える" },
      "エラー": { "std::invalid_argument": "spec が不正" }
    } */
    virtual void reset(const PhysicsWorldSpec& spec, std::uint64_t seed) = 0;

    /* {
      "責務": { "run": "登録済みの世界を、budget の上限まで reset 直後の状態から simulation する" },
      "処理": [
        "budget の値と seed の一致を検査する",
        "world を登録内容で作り直す",
        "全捕獲か max_steps に達するまで step を繰り返す"
      ],
      "引数": { "budget": "simulation の上限と時間刻み" },
      "戻り値": { "observation": "穴ごとの結果と状態ハッシュ" },
      "エラー": {
        "std::logic_error": "reset の前に呼ばれた",
        "std::invalid_argument": "budget が不正、または budget.seed が reset の seed と異なる"
      },
      "補足": ["run は何度呼んでも reset 直後から始まるため、同じ入力なら同じ結果になる"]
    } */
    virtual PhysicsObservation run(const PhysicsBudget& budget) = 0;
};

/* {
  "責務": { "PointMassBackend": "PointMassWorld を用いる PhysicsDecisionBackend の参照実装" },
  "フィールド": {
    "spec_": "reset で登録した世界の定義",
    "seed_": "reset で登録した seed",
    "ready_": "reset 済みかどうか",
    "world_": "run で使い回す世界（容量を再利用する）"
  },
  "処理": ["reset で登録する", "run で world を作り直して simulation する"],
  "補足": ["1手ごとに world の割り当てを増やさないため、容量は run の間で再利用する"]
} */
class PointMassBackend final : public PhysicsDecisionBackend {
  public:
    /* {
      "責務": { "reset": "世界の定義と seed を登録し、run の前提を整える" },
      "処理": ["spec と seed を保存する", "world を一度 reset して検証を通す"],
      "引数": {
        "spec": "世界の定義",
        "seed": "初期配置に使う乱数種"
      },
      "戻り値": {},
      "副作用": { "spec_・seed_・ready_・world_": "登録内容に置き換える" },
      "エラー": { "std::invalid_argument": "spec が不正" }
    } */
    void reset(const PhysicsWorldSpec& spec, std::uint64_t seed) override;

    /* {
      "責務": { "run": "登録済みの世界を budget の上限まで simulation し、結果を返す" },
      "処理": [
        "reset 済みか調べる",
        "budget を検証し、seed の一致を確かめる",
        "world を登録内容で reset する",
        "全捕獲または max_steps まで step する",
        "observation を返す"
      ],
      "引数": { "budget": "simulation の上限と時間刻み" },
      "戻り値": { "observation": "穴ごとの結果と状態ハッシュ" },
      "エラー": {
        "std::logic_error": "reset の前に呼ばれた",
        "std::invalid_argument": "budget が不正、または seed が一致しない、または body_count が max_bodies を超える"
      }
    } */
    PhysicsObservation run(const PhysicsBudget& budget) override;

  private:
    PhysicsWorldSpec spec_;
    std::uint64_t seed_ = 0;
    bool ready_ = false;
    PointMassWorld world_;
};

// 障害物の数の上限。穴1つにつき1個を置けるよう穴の上限と同じにする
inline constexpr std::size_t kMaxObstacles = 64; // #383

// 穴の数の上限。Issue #383 の benchmark（8/16/32/64 targets）の最大値
inline constexpr std::size_t kMaxTargets = 64; // #383

} // namespace kadoka::physics
