#pragma once

/*
{
  "責務": { "lexicographic_objective": "かたいやつ用の辞書順目的関数（負けない > 勝つ > 相手に判断を要求する）を、合法手の評価値から決定的に選ぶ純粋部分を提供する" },
  "依存": ["kadoka_shogi_bad_move_evaluator（安全手選択 select_safe_move と SafetySelectionConfig を再利用する）"],
  "補足": ["探索・学習・Core・対局評価には依存しない。win_value と opponent_pressure は呼び出し側が [0, 1] で与える"]
}
*/

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <optional>
#include <span>

namespace kadoka::lexicographic {

using shogi::Move;

/*
{
  "責務": { "ObjectiveCandidate": "1つの合法手について、辞書順目的関数の3段の入力（すべて [0, 1]）を保持する" },
  "フィールド": {
    "move": "評価対象の合法手",
    "loss_risk": "負けに近い危険の度合い（高いほど危険。悪手評価の badness を流用する）",
    "win_value": "勝ちへ近い度合い（高いほど勝ちへ近い）",
    "opponent_pressure": "相手へ判断を要求する度合い（高いほど相手の判断負荷が高い）",
    "uncertainty": "上記の値の不確かさ（高いほど同等とみなす幅が広がる）"
  }
}
*/
struct ObjectiveCandidate {
    Move move{};
    double loss_risk = 0.0;
    double win_value = 0.0;
    double opponent_pressure = 0.0;
    double uncertainty = 0.0;
};

/*
{
  "責務": { "LexicographicConfig": "辞書順目的関数の安全閾値と、同等とみなす幅（epsilon と不確かさの重み）を保持する" },
  "フィールド": {
    "safety": "安全手選択の設定。unsafe_threshold（既定 0.5）未満の loss_risk を安全候補とする。既定値は #15 の既定に合わせる",
    "epsilon": "同等とみなす基本の幅（非負の有限値。既定 0.05。桁は badness の 0.1 刻みに合わせ、仕様は #379 で未確定のため実測で校正する）",
    "uncertainty_weight": "不確かさを同等判定の幅へ加える重み（非負の有限値。既定 1.0、#379）"
  }
}
*/
struct LexicographicConfig {
    bad_move::SafetySelectionConfig safety{};
    double epsilon = 0.05; /* 仕様未確定の数値（#379）。badness の 0.1 刻みに合わせ、実測で校正する */
    double uncertainty_weight = 1.0; /* 仕様未確定の数値（#379）。不確かさを同等の幅へ1対1で加える */
};

/*
{
  "責務": { "LexicographicDecision": "辞書順目的関数の選択結果と、各段で残った候補数を保持する" },
  "フィールド": {
    "index": "選んだ候補の入力上の位置",
    "move": "選んだ合法手",
    "least_bad": "全候補が安全閾値以上で least-bad を返した場合は true",
    "loss_set_size": "負けにくさの段を通過した候補数（least_bad の時は 0）",
    "win_set_size": "勝ちへの段を通過した候補数（least_bad の時は 0）"
  }
}
*/
struct LexicographicDecision {
    std::size_t index = 0;
    Move move{};
    bool least_bad = false;
    std::size_t loss_set_size = 0;
    std::size_t win_set_size = 0;
};

/*
{
  "責務": { "is_equivalent": "2つの値が、不確かさを含めて同等とみなせるかを判定する" },
  "処理": [
    "同等の幅 = epsilon + uncertainty_weight * (lhs の不確かさ + rhs の不確かさ) を求める",
    "差の絶対値が同等の幅以下なら同等とする"
  ],
  "引数": {
    "lhs": "比較する値の一方",
    "rhs": "比較する値の他方",
    "lhs_uncertainty": "lhs の不確かさ",
    "rhs_uncertainty": "rhs の不確かさ",
    "config": "epsilon と uncertainty_weight を含む設定"
  },
  "戻り値": { "equivalent": "同等とみなせる時 true" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値・不確かさ・設定が非有限または範囲外の時" },
  "補足": ["同等判定は差の絶対値で行うため、比較の順序によらず結果は同じになる"]
}
*/
[[nodiscard]] bool is_equivalent(double lhs, double rhs, double lhs_uncertainty, double rhs_uncertainty,
                                 const LexicographicConfig& config);

/*
{
  "責務": { "choose_lexicographic": "合法手の候補から、負けない > 勝つ > 相手に判断を要求するの辞書順で1手を決定的に選ぶ" },
  "処理": [
    "候補と設定の値域を検査し、同一の着手の重複を拒否する",
    "loss_risk で安全閾値未満の候補を安全候補とし、最も負けにくい手を bad_move::select_safe_move で求める",
    "全候補が閾値以上なら least-bad としてその手を返し、後段の段は通さない",
    "最も負けにくい手と同等な安全候補の集合を作る（負けにくさの段）",
    "その集合の中で win_value が最大の手と同等な候補の集合を作る（勝ちへの段）",
    "その集合の中で opponent_pressure が最大の手を選ぶ（相手への判断要求の段）。同点は入力順で先の手"
  ],
  "引数": {
    "candidates": "合法手ごとの候補の列（順序は同点時の決定に使う）",
    "config": "安全閾値・同等の幅の設定"
  },
  "戻り値": { "decision": "選んだ手と段ごとの候補数。候補が空なら nullopt" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "候補の値が非有限・範囲外、同一の着手の重複、設定が不正な時" },
  "補足": [
    "上位の段は下位の段の重み付き和で覆せない（同等の幅の外にある危険手は負けにくさの段で必ず除外される）",
    "探索・学習・Core の局面評価には依存しない。値の算出は呼び出し側の責務",
    "未実装（依存: #298 の punishability、#300 の uncertainty_abstention、#291 の pareto_selection、探索・学習の実測）"
  ]
}
*/
[[nodiscard]] std::optional<LexicographicDecision> choose_lexicographic(std::span<const ObjectiveCandidate> candidates,
                                                                        const LexicographicConfig& config);

} // namespace kadoka::lexicographic
