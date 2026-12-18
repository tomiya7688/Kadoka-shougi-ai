#include "kadoka/obake_kadoka/kadoka_distraction.hpp"

namespace kadoka::shogi::obake_kadoka {

KadokaDistractionOutcome KadokaDistraction::roll(KadokaRandom& rng, const KadokaConfig& config) const {
    KadokaDistractionOutcome outcome{};
    if (!config.distraction_enabled) {
        return outcome;
    }
    if (!rng.roll_per_10000(config.distraction_rate_per_10000)) {
        return outcome;
    }
    outcome.occurred = true;
    outcome.reasons.push_back(KadokaReason::MikanFound);
    // 半分は「食べて美味しい」まで続く思考、残りは見つけただけで終わる
    if (rng.below(2U) == 0U) {
        outcome.reasons.push_back(KadokaReason::MikanEat);
        outcome.reasons.push_back(KadokaReason::MikanTasty);
    }
    outcome.candidate_cut = config.distraction_candidate_cut;
    outcome.exploration_cost = config.distraction_exploration_cost;
    return outcome;
}

} // namespace kadoka::shogi::obake_kadoka
