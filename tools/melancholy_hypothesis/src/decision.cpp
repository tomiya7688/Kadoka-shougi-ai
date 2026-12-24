#include "kadoka/melancholy/decision.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::melancholy {

/*
{
  "責務": { "decision_score": "候補手1つの DecisionScore を計算する" },
  "処理": [
    "候補の値を検査する",
    "base_strength に支持効用・頑健性の重み付き和を足し、反証済み前提とリスクの重み付き和を引く"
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
double decision_score(const CandidateEvaluation& candidate, const DecisionWeights& weights) {
    if (!std::isfinite(candidate.base_strength)) {
        throw std::invalid_argument("base_strength は有限である必要があります（#418）");
    }
    if (!(candidate.robustness >= 0.0 && candidate.robustness <= 1.0)) {
        throw std::invalid_argument("robustness は [0,1] である必要があります（#418）");
    }
    if (!(candidate.supported_utility >= 0.0) || !(candidate.unresolved_risk >= 0.0)) {
        throw std::invalid_argument("支持効用と未解決リスクは 0 以上である必要があります（#418）");
    }
    const double falsified = static_cast<double>(candidate.falsified_assumptions);
    return candidate.base_strength + weights.supported_utility * candidate.supported_utility +
           weights.robustness * candidate.robustness - weights.falsified_penalty * falsified -
           weights.unresolved_risk * candidate.unresolved_risk;
}

/*
{
  "責務": { "synthesize_decision": "候補の中から DecisionScore が最大の手を選ぶ" },
  "処理": [
    "各候補の DecisionScore を順に計算する",
    "厳密に大きい時だけ更新するので、同点は添字の小さい方が残る"
  ],
  "引数": {
    "candidates": "候補手の列",
    "weights": "各項の重み"
  },
  "戻り値": { "outcome": "候補が1つも無ければ std::nullopt。ある時は選んだ添字と点数" },
  "エラー": { "std::invalid_argument": "候補の評価値が不正" },
  "副作用": ["なし"]
}
*/
std::optional<DecisionOutcome> synthesize_decision(std::span<const CandidateEvaluation> candidates,
                                                   const DecisionWeights& weights) {
    std::optional<DecisionOutcome> best;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const double score = decision_score(candidates[index], weights);
        if (!best || score > best->score) {
            best = DecisionOutcome{index, score};
        }
    }
    return best;
}

} /* namespace kadoka::melancholy */
