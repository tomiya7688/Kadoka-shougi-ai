#pragma once

#include "kadoka/physics/physics_decision.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::physics {

/* {
  "責務": { "PhysicsFrame": "ある時点の全物体の状態を保持する" },
  "フィールド": {
    "step": "実行済みステップ数",
    "bodies": "全物体の状態"
  }
} */
struct PhysicsFrame {
    std::uint64_t step = 0;
    std::vector<PhysicsBody> bodies;
};

/* {
  "責務": { "PhysicsTrace": "League GUI などが描画できる、1手分の simulation の記録" },
  "フィールド": {
    "world": "世界の定義",
    "seed": "乱数種",
    "frames": "初期状態、stride ごと、最終状態の記録",
    "observation": "最終結果"
  }
} */
struct PhysicsTrace {
    PhysicsWorldSpec world;
    std::uint64_t seed = 0;
    std::vector<PhysicsFrame> frames;
    PhysicsObservation observation;
};

/* {
  "責務": { "trace_point_mass": "参照実装で simulation しながら状態を記録する" },
  "処理": ["PointMassBackend の run と同じ手順で step し、stride ごとに記録する"],
  "引数": {
    "spec": "世界の定義",
    "budget": "上限と時間刻みと乱数種",
    "stride": "記録する間隔（ステップ数）。1以上"
  },
  "戻り値": { "trace": "記録。observation は同じ入力の PointMassBackend と一致する" },
  "エラー": { "std::invalid_argument": "spec・budget が不正、または stride が0" },
  "補足": ["参照実装だけが対象。外部エンジンの backend は対象外"]
} */
PhysicsTrace trace_point_mass(const PhysicsWorldSpec& spec, const PhysicsBudget& budget, std::uint32_t stride);

/* {
  "責務": { "to_json": "trace を schema_version 付きの JSON 文字列にする" },
  "処理": ["世界・記録・結果を書き出す。未捕獲の到達時刻は null にする"],
  "引数": { "trace": "記録" },
  "戻り値": { "json": "JSON 文字列。state_hash は精度を保つため文字列にする" }
} */
std::string to_json(const PhysicsTrace& trace);

} // namespace kadoka::physics
