#pragma once

/* {
  "責務": {
    "CoreRegretAdapter": "Core（#217）の合法手・着手・終局判定を使い、盤面から候補手×場合の評価行列を作る（HindsightOracle の入力）"
  },
  "依存": [
    "kadoka_shogi_core",
    "kadoka_shogi_minimax_regret（RegretMatrix・Scenario）",
    "kadoka_shogi_minimax_regret_ext（ScenarioCombo）"
  ]
} */

#include "kadoka/minimax_regret/minimax_regret.hpp"
#include "kadoka/minimax_regret/scenario_generator.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <functional>
#include <vector>

namespace kadoka::minimax_regret {

/* {
  "責務": {
    "PositionEvaluator": "局面と評価器の添字から、根の手番側から見た評価値を返す評価の差し替え口"
  },
  "処理": [
    "局面を評価器の添字で評価する",
    "根の手番側から見た有限の評価値を返す"
  ],
  "引数": {
    "leaf": "評価する局面",
    "evaluator_index": "評価器の添字（ScenarioFactor の並び）"
  },
  "戻り値": {
    "value": "根の手番側から見た有限の評価値"
  },
  "副作用": [
    "評価器の内部状態を変えてよい"
  ],
  "補足": [
    "評価値の符号（どちらの手番側から見るか）は評価器の責任とする"
  ]
} */
using PositionEvaluator = std::function<double(const shogi::Position& leaf, std::size_t evaluator_index)>;

/* {
  "責務": {
    "CoreRegretProblem": "盤面から作った候補手・場合・評価行列と計算の状態の一組"
  },
  "フィールド": {
    "candidates": "候補手の一覧（行列の行と同じ順）",
    "combos": "場合の組の一覧（行列の列と同じ順）",
    "matrix": "評価行列（未評価のセルは欠損）",
    "evaluation_count": "評価器の呼び出し回数（計算量の指標）",
    "complete": "全セルを評価したなら true",
    "terminal_status": "根の局面の終局判定"
  }
} */
struct CoreRegretProblem {
    std::vector<shogi::Move> candidates;
    std::vector<ScenarioCombo> combos;
    RegretMatrix matrix;
    std::size_t evaluation_count;
    bool complete;
    shogi::TerminalPositionStatus terminal_status;
};

/* {
  "責務": {
    "build_core_regret_matrix": "根の局面の合法手を候補手とし、場合ごとに評価して後悔の入力になる評価行列を作る"
  },
  "処理": [
    "根の終局判定を求める",
    "根の合法手を候補手にする",
    "候補手ごとに、相手方策に従って評価値を求める",
    "取消が要求されたら残りの候補手を欠損のまま止める"
  ],
  "引数": {
    "root": "根の局面",
    "combos": "場合の組の一覧",
    "evaluate": "評価の差し替え口",
    "is_cancelled": "取消の判定（空なら取り消さない）"
  },
  "戻り値": {
    "problem": "候補手・場合・評価行列の組"
  },
  "副作用": [
    "評価器の内部状態を変えてよい"
  ],
  "エラー": [
    "評価値が非有限なら RegretMatrix::set_value が invalid_argument を送出する"
  ],
  "補足": [
    "相手方策 AdversarialReply は、相手の合法応手の評価の最小を値にする（合法応手が無ければ着手後の局面をそのまま評価する）",
    "千日手など履歴に依存する終局は #217 の履歴接続後に扱う（本版では局面だけで判定する）",
    "探索木の深さは2（自分の着手と相手の応手）に限る。深い探索の接続は #217 の後続とする"
  ]
} */
CoreRegretProblem build_core_regret_matrix(const shogi::Position& root, std::vector<ScenarioCombo> combos,
                                           const PositionEvaluator& evaluate,
                                           const std::function<bool()>& is_cancelled);

} // namespace kadoka::minimax_regret
