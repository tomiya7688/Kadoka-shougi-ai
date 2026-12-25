#pragma once

/*
{
  "責務": "候補手の DecisionScore と最終決定の合成を提供する（#418）。最有力仮説の手だけを選ばず、支持・頑健性・反証済み前提・未解決リスクを合算する",
  "依存": "標準ライブラリのみ"
}
*/

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace kadoka::melancholy {

/*
{
  "責務": { "CandidateEvaluation": "候補手1つについて決定に使う評価値を保持する" },
  "フィールド": {
    "move": "候補手の表示名（ログ用）",
    "base_strength": "候補手自体の強さ（既存の評価値を正規化した値）。有限値",
    "supported_utility": "支持されている仮説（#418）がこの手を支持する度合いの合計。0以上",
    "robustness": "生存する仮説（#418）のうち、この手が許容される割合。[0,1]",
    "falsified_assumptions": "この手が前提にしている反証済み仮説（#418）の数",
    "unresolved_risk": "未検査の仮説（#418）に由来する未解決リスク。0以上"
  }
}
*/
struct CandidateEvaluation {
    std::string move;
    double base_strength = 0.0;
    double supported_utility = 0.0;
    double robustness = 0.0;
    std::size_t falsified_assumptions = 0;
    double unresolved_risk = 0.0;
};

/*
{
  "責務": { "DecisionWeights": "DecisionScore の各項の重みを保持する" },
  "フィールド": {
    "supported_utility": "支持された仮説（#418）の効用の重み",
    "robustness": "頑健性の重み",
    "falsified_penalty": "反証済み前提1つあたりの減点の重み",
    "unresolved_risk": "未解決リスクの減点の重み"
  },
  "補足": ["既定値は初期値。実測後に調整する（#418）"]
}
*/
struct DecisionWeights {
    double supported_utility = 1.0;
    double robustness = 0.5;
    double falsified_penalty = 0.5;
    double unresolved_risk = 1.0;
};

/*
{
  "責務": { "DecisionOutcome": "最終決定の選んだ候補と、その DecisionScore を保持する" },
  "フィールド": {
    "index": "選んだ候補の添字",
    "score": "選んだ候補の DecisionScore"
  }
}
*/
struct DecisionOutcome {
    std::size_t index = 0;
    double score = 0.0;
};

/*
{
  "責務": { "decision_score": "候補手1つの DecisionScore を計算する" },
  "処理": [
    "base_strength + supported_utility * 重み + robustness * 重み",
    "から falsified_assumptions * falsified_penalty と unresolved_risk * 重み を引く"
  ],
  "引数": {
    "candidate": "評価する候補",
    "weights": "各項の重み"
  },
  "戻り値": { "score": "DecisionScore" },
  "エラー": { "std::invalid_argument": "robustness が [0,1] の外、base_strength が有限でない、または効用・リスクが負" },
  "副作用": ["なし"]
}
*/
double decision_score(const CandidateEvaluation& candidate, const DecisionWeights& weights);

/*
{
  "責務": { "synthesize_decision": "候補の中から DecisionScore が最大の手を選ぶ（最終決定の合成）" },
  "処理": [
    "各候補の DecisionScore を計算する",
    "最大のものを選ぶ。同点は添字の小さい方を選ぶ（決定性の確保）"
  ],
  "引数": {
    "candidates": "候補手の列",
    "weights": "各項の重み"
  },
  "戻り値": { "outcome": "候補が1つも無ければ std::nullopt。ある時は選んだ添字と点数" },
  "エラー": { "std::invalid_argument": "候補の評価値が不正（decision_score と同じ条件）" },
  "副作用": ["なし"],
  "補足": ["未検査の仮説（#418）が残っていても、期限内の最善の堅実な手を選ぶ（Endless Doubt の防止）"]
}
*/
std::optional<DecisionOutcome> synthesize_decision(std::span<const CandidateEvaluation> candidates,
                                                   const DecisionWeights& weights);

} /* namespace kadoka::melancholy */
