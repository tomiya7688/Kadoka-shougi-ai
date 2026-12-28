#include "kadoka/rom/rom_objective.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::rom {

/*
{
  "責務": { "RomObjective": "重みを受け取って評価器を作る" },
  "引数": { "weights": "ROM スコア式の重み" },
  "戻り値": {},
  "副作用": {},
  "エラー": {}
}
*/
RomObjective::RomObjective(RomWeights weights) : weights_(std::move(weights)) {}

/*
{
  "責務": { "evaluate": "候補1手を ROM の観点で評価する" },
  "処理": [
    "候補の before を確かめる",
    "analyze_candidate で特徴量を計算する",
    "rom_score でスコアにする",
    "内訳を metrics に並べる",
    "結果を検査する"
  ],
  "引数": {
    "candidate": "候補の文脈（before と move を使う）",
    "episode": "対局状態（ROM は使わない）"
  },
  "戻り値": { "result": "score・confidence・metrics" },
  "副作用": {},
  "エラー": { "invalid_argument": "candidate.before が空、または結果が範囲外" }
}
*/
specialty::ObjectiveResult RomObjective::evaluate(const specialty::CandidateContext& candidate,
                                                  const specialty::EpisodeState& /*episode*/) const {
    if (candidate.before == nullptr)
        throw std::invalid_argument("candidate.before must not be null");

    const RomFeatures features = analyze_candidate(*candidate.before, candidate.move);
    specialty::ObjectiveResult result;
    result.score = rom_score(features, weights_);
    result.confidence = 1.0;
    result.metrics = {
        {"contact_before", static_cast<double>(features.contact_before)},
        {"contact_after", static_cast<double>(features.contact_after)},
        {"disengagement_gain", static_cast<double>(features.disengagement)},
        {"mutual_after", static_cast<double>(features.mutual_after)},
        {"retaliation_count", static_cast<double>(features.retaliation_count)},
        {"safe_escape_count", static_cast<double>(features.safe_escape_count)},
        {"escape_depth", static_cast<double>(features.escape_depth)},
        {"escape_branching", static_cast<double>(features.escape_branching)},
        {"enemy_reply_count", static_cast<double>(features.enemy_reply_count)},
        {"pressure_replies", static_cast<double>(features.pressure_replies)},
        {"cornering_replies", static_cast<double>(features.cornering_replies)},
        {"counter_threat_value", static_cast<double>(features.counter_threat_value)},
        {"mate_threat", features.mate_threat ? 1.0 : 0.0},
        {"one_sided_gain", features.one_sided_gain},
        {"slugfest_risk", features.slugfest_risk},
        {"escape_quality", features.escape_quality},
        {"pursuit_cost", features.pursuit_cost},
        {"dead_end_risk", features.dead_end_risk},
        {"safe_hit", features.safe_hit ? 1.0 : 0.0},
        {"threat_mode", static_cast<double>(static_cast<int>(features.mode))},
        {"immediate_escape_count", static_cast<double>(features.immediate_escape_count)},
    };
    specialty::validate_objective_result(result);
    return result;
}

} // namespace kadoka::rom
