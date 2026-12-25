#include "kadoka/specialty/seesaw_objective.hpp"

namespace kadoka::specialty::seesaw {

/*
{
  "責務": {
    "SeesawObjective": "重みを検査して評価器を作る"
  },
  "引数": {
    "weights": "成分の重み"
  },
  "戻り値": [
    "なし"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "重みが不正なら invalid_argument"
  ]
}
*/
SeesawObjective::SeesawObjective(SymmetryWeights weights) : weights_(weights) {
    validate_symmetry_weights(weights_);
}

/*
{
  "責務": {
    "evaluate": "候補の手先の局面の合成対称度を評価する"
  },
  "処理": [
    "1: candidate.after の成分を測る",
    "2: score を 2*total-1 にする",
    "3: metrics に成分・残存非対称度・（手前があれば）RepairGain を入れる"
  ],
  "引数": {
    "candidate": "候補の文脈",
    "episode": "対局状態（使わない）"
  },
  "戻り値": [
    "result: score は [-1,1]、confidence は 1.0、metrics は成分ごとの値"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "結果が範囲外なら invalid_argument"
  ]
}
*/
ObjectiveResult SeesawObjective::evaluate(const CandidateContext& candidate, const EpisodeState& episode) const {
    // 1-ply かつ stateless のため、対局状態は読まない
    static_cast<void>(episode);

    const SymmetryComponents components = measure_symmetry(candidate.after, weights_);
    ObjectiveResult result;
    result.score = 2.0 * components.total - 1.0;
    result.confidence = 1.0;
    result.metrics.push_back(Metric{"piece", components.piece});
    result.metrics.push_back(Metric{"ownership", components.ownership});
    result.metrics.push_back(Metric{"shape", components.shape});
    result.metrics.push_back(Metric{"control", components.control});
    result.metrics.push_back(Metric{"mobility", components.mobility});
    result.metrics.push_back(Metric{"total", components.total});
    result.metrics.push_back(Metric{"residual_asymmetry", residual_asymmetry(components)});
    if (candidate.before != nullptr) {
        result.metrics.push_back(Metric{"repair_gain", repair_gain(*candidate.before, candidate.after, weights_)});
    }
    validate_objective_result(result);
    return result;
}

} // namespace kadoka::specialty::seesaw
