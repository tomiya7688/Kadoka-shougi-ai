#pragma once

#include "kadoka/physics/physics_decision.hpp"

#include <cstddef>
#include <limits>
#include <vector>

namespace kadoka::physics {

// 物理結果から着手を決められなかったことを表す添字
inline constexpr std::size_t kNoDecision = std::numeric_limits<std::size_t>::max();

/* {
  "責務": { "choose_move_index": "PhysicsObservation から、最も多く物体が集まった穴（合法手）の添字を選ぶ" },
  "処理": [
    "move_mass が最大の穴を選ぶ",
    "同じ move_mass の穴は arrival_time が早い方を選ぶ",
    "それも同じなら添字の小さい方を選ぶ",
    "全ての move_mass が 0 なら決められないとして kNoDecision を返す"
  ],
  "引数": { "observation": "simulation の結果。move_mass と arrival_time の長さは一致している必要がある" },
  "戻り値": { "index": "選んだ穴の添字（PhysicsWorldSpec::targets の添字）、または kNoDecision" },
  "エラー": { "std::invalid_argument": "move_mass と arrival_time の長さが一致しない、または空" },
  "補足": [
    "既定の決定規則である。Issue #383 の玉転がし・アリの巣などで決め直す場合は、この関数を差し替える",
    "規則は純粋関数で、乱数や時刻に依存しない"
  ]
} */
std::size_t choose_move_index(const PhysicsObservation& observation);

/* {
  "責務": { "seed_sensitivity": "同じ局面を複数の seed で simulation したときに、決定がどれだけ割れたかを 0 以上 1 以下で返す" },
  "処理": [
    "最も多く選ばれた決定の件数を数える（kNoDecision も1つの値として数える）",
    "1 から、その件数を全件数で割った値を引く"
  ],
  "引数": { "decisions": "seed ごとに choose_move_index で得た添字" },
  "戻り値": { "sensitivity": "0 なら全 seed が同じ決定、1 に近いほど決定が割れている" },
  "エラー": { "std::invalid_argument": "decisions が空" },
  "補足": ["Issue #383 の「seed sensitivity」の測定。閾値は既定値を置かず、呼び出し側が判定する"]
} */
double seed_sensitivity(const std::vector<std::size_t>& decisions);

/* {
  "責務": { "direct_agreement": "物理の決定と直接評価の決定が一致した割合を返す" },
  "処理": [
    "同じ添字の組の件数を数える",
    "kNoDecision は一致とみなさない",
    "一致件数を全件数で割る"
  ],
  "引数": {
    "physics": "物理の決定の列",
    "evaluator": "直接評価の決定の列。physics と同じ長さ"
  },
  "戻り値": { "agreement": "0 以上 1 以下の一致率" },
  "エラー": { "std::invalid_argument": "長さが一致しない、または空" }
} */
double direct_agreement(const std::vector<std::size_t>& physics, const std::vector<std::size_t>& evaluator);

/* {
  "責務": { "physics_contribution": "物理が直接評価の決定を変えた割合を返す" },
  "処理": ["1 から direct_agreement の値を引く"],
  "引数": {
    "physics": "物理の決定の列",
    "evaluator": "直接評価の決定の列。physics と同じ長さ"
  },
  "戻り値": { "contribution": "0 以上 1 以下。0 なら物理は直接評価と常に同じ手を選んだ" },
  "エラー": { "std::invalid_argument": "長さが一致しない、または空" },
  "補足": ["kNoDecision を含む組は、物理が直接評価の決定を変えた側として数える"]
} */
double physics_contribution(const std::vector<std::size_t>& physics, const std::vector<std::size_t>& evaluator);

} // namespace kadoka::physics
