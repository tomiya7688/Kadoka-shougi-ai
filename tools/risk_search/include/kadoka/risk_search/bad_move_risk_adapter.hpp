#pragma once

/* {
  "責務": "BadMoveEvaluator の悪手評価（高いほど危険）を RiskSearchStrategy の効用へ接続し、危険度 risk を返す adapter を提供する",
  "依存": ["kadoka_shogi_risk_search", "kadoka_shogi_bad_move_evaluator"]
} */

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"

namespace kadoka::risk_search {

/* {
  "責務": {"apply_bad_move_risk": "合法手ごとの悪手評価を効用に直して集約し、risk を入れた評価を返す"},
  "処理": [
    "1: full_loss_value が正の有限値かを確かめる",
    "2: 各手の badness が [0, 1] の有限値かを確かめる",
    "3: 効用 -(badness × full_loss_value) を長さ1の列にして戦略で集約する",
    "4: risk = clamp(-agg / full_loss_value, 0, 1) を BadMoveScore.risk に入れ、入力と同じ順序で返す"
  ],
  "引数": {
    "strategy": "集約方式（WorstCaseStrategy または CvarStrategy）",
    "evaluation": "合法手ごとの悪手評価（件数と順序を保つ）",
    "full_loss_value": "駒損の上限価値（正の有限値。BadMoveEvaluator の既定は 10、仮の値（#54））"
  },
  "戻り値": {"evaluation": "risk を入れた評価。入力と同じ件数・同じ順序。confidence と badness は入力の値のまま"},
  "エラー": {"std::invalid_argument": "full_loss_value が正の有限値でない、または badness が [0, 1] の有限値でない場合"},
  "補足": ["v1 の BadMoveEvaluator は相手の最大の駒損を集約済みのため、効用の列は長さ1になる"]
} */
[[nodiscard]] bad_move::BadMoveEvaluation apply_bad_move_risk(const RiskSearchStrategy& strategy,
                                                              const bad_move::BadMoveEvaluation& evaluation,
                                                              double full_loss_value);

} /* namespace kadoka::risk_search */
