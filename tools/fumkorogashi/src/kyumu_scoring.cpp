#include "kadoka/fumkorogashi/kyumu_scoring.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::fumkorogashi {
namespace {

/* {
  "責務": "値が有限で [0, 1] に収まることを確かめる",
  "処理": ["値が非有限、または範囲外なら例外を送出する"],
  "引数": { "value": "検査する値", "name": "例外文に載せる成分名" },
  "戻り値": "なし",
  "エラー": "範囲外または非有限なら std::invalid_argument",
  "補足": "範囲の端 0 と 1 は許す"
} */
void require_unit(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は [0, 1] の有限値である必要があります");
    }
}

/* {
  "責務": "値が有限かつ 0 以上であることを確かめる",
  "処理": ["値が非有限、または負なら例外を送出する"],
  "引数": { "value": "検査する値", "name": "例外文に載せる成分名" },
  "戻り値": "なし",
  "エラー": "負または非有限なら std::invalid_argument",
  "補足": "上限は設けない"
} */
void require_non_negative(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上の有限値である必要があります");
    }
}

/* {
  "責務": "値が有限であることを確かめる",
  "処理": ["値が非有限なら例外を送出する"],
  "引数": { "value": "検査する値", "name": "例外文に載せる名前" },
  "戻り値": "なし",
  "エラー": "非有限なら std::invalid_argument",
  "補足": "符号と範囲は問わない"
} */
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限値である必要があります");
    }
}

} // namespace

double entering_king_value(const EnteringKingFeatures& features) {
    require_unit(features.entry_probability, "entry_probability");
    require_unit(features.survival_after_entry, "survival_after_entry");
    require_unit(features.enemy_camp_mobility, "enemy_camp_mobility");
    require_unit(features.piece_point_retention, "piece_point_retention");
    require_unit(features.supporting_piece_penetration, "supporting_piece_penetration");
    require_unit(features.declaration_feasibility, "declaration_feasibility");
    require_unit(features.opponent_mate_difficulty, "opponent_mate_difficulty");
    require_unit(features.entry_trap_risk, "entry_trap_risk");
    require_unit(features.material_deficit, "material_deficit");
    require_unit(features.counter_declaration_risk, "counter_declaration_risk");

    // 正の成分の和
    const double gain = features.entry_probability + features.survival_after_entry + features.enemy_camp_mobility +
                        features.piece_point_retention + features.supporting_piece_penetration +
                        features.declaration_feasibility + features.opponent_mate_difficulty;
    // 減点の成分の和
    const double penalty = features.entry_trap_risk + features.material_deficit + features.counter_declaration_risk;
    return gain - penalty;
}

double active_king_value(const ActiveKingFeatures& features) {
    require_unit(features.support_value, "support_value");
    require_unit(features.capture_value, "capture_value");
    require_unit(features.space_gain, "space_gain");
    require_unit(features.opponent_restriction, "opponent_restriction");
    require_unit(features.escort_synergy, "escort_synergy");
    require_unit(features.endgame_activation, "endgame_activation");
    require_unit(features.check_exposure, "check_exposure");
    require_unit(features.mate_risk, "mate_risk");
    require_unit(features.escape_loss, "escape_loss");
    require_unit(features.tactical_fragility, "tactical_fragility");

    // 正の成分の和
    const double gain = features.support_value + features.capture_value + features.space_gain +
                        features.opponent_restriction + features.escort_synergy + features.endgame_activation;
    // 減点の成分の和
    const double penalty =
        features.check_exposure + features.mate_risk + features.escape_loss + features.tactical_fragility;
    return gain - penalty;
}

double corridor_score(const CorridorFeatures& features) {
    require_unit(features.forward_progress, "forward_progress");
    require_unit(features.escort_density, "escort_density");
    require_unit(features.local_control, "local_control");
    require_unit(features.retreat_options, "retreat_options");
    require_unit(features.check_probability, "check_probability");
    require_unit(features.mate_probability, "mate_probability");
    require_unit(features.tactical_cutoff, "tactical_cutoff");

    // 正の成分の和
    const double gain =
        features.forward_progress + features.escort_density + features.local_control + features.retreat_options;
    // 減点の成分の和
    const double penalty = features.check_probability + features.mate_probability + features.tactical_cutoff;
    return gain - penalty;
}

double check_tax(const CheckTaxFeatures& features) {
    require_non_negative(features.expected_forced_king_moves, "expected_forced_king_moves");
    require_non_negative(features.initiative_loss, "initiative_loss");
    require_non_negative(features.route_disruption, "route_disruption");
    require_non_negative(features.mate_escalation_risk, "mate_escalation_risk");

    return features.expected_forced_king_moves + features.initiative_loss + features.route_disruption +
           features.mate_escalation_risk;
}

double identity_score(const IdentityFeatures& features) {
    require_non_negative(features.king_forward_progress, "king_forward_progress");
    require_non_negative(features.front_king_duration, "front_king_duration");
    require_non_negative(features.active_king_contribution, "active_king_contribution");

    return features.king_forward_progress + features.front_king_duration + features.active_king_contribution;
}

bool should_push_forward(const double forward_value, const double tax) {
    require_finite(forward_value, "forward_value");
    require_finite(tax, "tax");
    // 同値は押さない
    return forward_value > tax;
}

std::optional<std::size_t> select_identity_candidate(std::span<const IdentityCandidate> candidates, const double lambda,
                                                     const double safety_floor) {
    require_non_negative(lambda, "lambda");
    require_unit(safety_floor, "safety_floor");

    std::optional<std::size_t> best;
    double best_score = 0.0;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const IdentityCandidate& candidate = candidates[index];
        require_finite(candidate.win_value, "win_value");
        require_finite(candidate.identity_score, "identity_score");
        require_unit(candidate.tactical_safety, "tactical_safety");

        // 棒玉の制約の外、または安全下限未満の手は対象外
        if (!candidate.identity_compliant || candidate.tactical_safety < safety_floor) {
            continue;
        }
        const double score = candidate.win_value + lambda * candidate.identity_score;
        // 同点は先に見た（添字の小さい）候補を残す
        if (!best || score > best_score) {
            best = index;
            best_score = score;
        }
    }
    return best;
}

} // namespace kadoka::fumkorogashi
