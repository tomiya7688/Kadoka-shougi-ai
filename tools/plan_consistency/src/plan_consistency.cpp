#include "kadoka/plan_consistency/plan_consistency.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::plan_consistency {

namespace {

/* {
  "責務": "値が有限かを確かめる",
  "処理": ["std::isfinite で判定する"],
  "引数": {"value": "検査する値"},
  "戻り値": {"finite": "有限なら true"}
} */
bool finite(double value) {
    return std::isfinite(value);
}

/* {
  "責務": "値が [0, 1] に入るかを確かめる",
  "処理": ["有限で 0 以上 1 以下なら true"],
  "引数": {"value": "検査する値"},
  "戻り値": {"in_unit": "範囲内なら true"}
} */
bool in_unit(double value) {
    return finite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": "コミットメントを [0, 1] に収める",
  "処理": ["0 未満は 0、1 超は 1 にする"],
  "引数": {"value": "収める値"},
  "戻り値": {"clamped": "収めた値"}
} */
double clamp_unit(double value) {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

void validate(const PlanParameters& parameters) {
    const double values[] = {
        parameters.lambda,
        parameters.mu,
        parameters.commitment_initial,
        parameters.commitment_step,
        parameters.contradiction_event_threshold,
        parameters.revision_threshold,
        parameters.investment_weight,
        parameters.commitment_weight,
        parameters.structure_weight,
        parameters.tempo_weight,
    };
    for (const double value : values) {
        if (!finite(value) || value < 0.0) {
            throw std::invalid_argument("plan parameters must be finite and non-negative");
        }
    }
    if (!in_unit(parameters.commitment_initial)) {
        throw std::invalid_argument("commitment_initial must be in [0, 1]");
    }
}

void validate(const MoveFeatures& features) {
    const double unit_values[] = {
        features.goal_progress,     features.subgoal_progress, features.structural_alignment,
        features.future_enablement, features.contradiction,    features.structural_incompatibility,
    };
    for (const double value : unit_values) {
        if (!in_unit(value)) {
            throw std::invalid_argument("move feature must be finite and in [0, 1]");
        }
    }
    if (!finite(features.board_value)) {
        throw std::invalid_argument("board_value must be finite");
    }
    if (!finite(features.lost_tempo) || features.lost_tempo < 0.0) {
        throw std::invalid_argument("lost_tempo must be finite and non-negative");
    }
}

double plan_consistency(const MoveFeatures& features) {
    return features.goal_progress + features.subgoal_progress + features.structural_alignment +
           features.future_enablement - features.contradiction;
}

PlanEvent classify_move(const MoveFeatures& features, const PlanParameters& parameters) {
    if (features.contradiction >= parameters.contradiction_event_threshold) {
        return PlanEvent::Contradiction;
    }
    if (features.goal_progress + features.subgoal_progress > 0.0) {
        return PlanEvent::Progress;
    }
    if (plan_consistency(features) > 0.0) {
        return PlanEvent::Support;
    }
    return PlanEvent::Neutral;
}

double switch_cost(const PlanState& state, const MoveFeatures& features, const PlanParameters& parameters) {
    return parameters.investment_weight * state.investment + parameters.commitment_weight * state.commitment +
           parameters.structure_weight * features.structural_incompatibility +
           parameters.tempo_weight * features.lost_tempo;
}

double candidate_score(const PlanState& state, const MoveFeatures& features, bool emergency,
                       const PlanParameters& parameters) {
    // 緊急時は計画の項（一貫性と変更コスト）を無効にし、盤面評価だけで選ぶ
    if (emergency) {
        return features.board_value;
    }
    // 計画を捨てる手（矛盾が大きい手）にだけ変更コストを乗せる
    return features.board_value + parameters.lambda * plan_consistency(features) -
           parameters.mu * features.contradiction * switch_cost(state, features, parameters);
}

ChoiceResult choose_move(const PlanState& state, std::span<const MoveFeatures> candidates, bool emergency,
                         const PlanParameters& parameters) {
    validate(parameters);
    if (candidates.empty()) {
        return ChoiceResult{std::nullopt, "no_candidates"};
    }
    std::size_t best_index = 0;
    double best_score = 0.0;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        validate(candidates[index]);
        const double score = candidate_score(state, candidates[index], emergency, parameters);
        // 同点は添字が小さい候補を残す（厳密な大小比較のみで更新する）
        if (index == 0 || score > best_score) {
            best_index = index;
            best_score = score;
        }
    }
    return ChoiceResult{best_index, ""};
}

PlanState commit_move(const PlanState& state, PlanEvent event, const MoveFeatures& features,
                      const PlanParameters& parameters) {
    validate(parameters);
    validate(features);
    if (event == PlanEvent::Revision || event == PlanEvent::Emergency) {
        throw std::invalid_argument("revision events must go through revise_plan");
    }
    PlanState next = state;
    switch (event) {
    case PlanEvent::Progress:
        // 下位目標は総数を超えて増やさない
        if (next.subgoal_total > 0 && next.subgoal_done < next.subgoal_total) {
            ++next.subgoal_done;
        }
        next.commitment = clamp_unit(next.commitment + parameters.commitment_step);
        next.evidence_for += 1.0;
        next.investment += features.goal_progress + features.subgoal_progress;
        break;
    case PlanEvent::Support:
        next.commitment = clamp_unit(next.commitment + parameters.commitment_step / 2.0);
        next.evidence_for += 1.0;
        break;
    case PlanEvent::Contradiction:
        next.commitment = clamp_unit(next.commitment - 2.0 * parameters.commitment_step);
        next.evidence_against += features.contradiction;
        break;
    case PlanEvent::Neutral:
        break;
    case PlanEvent::Revision:
    case PlanEvent::Emergency:
        break;
    }
    return next;
}

RevisionDecision decide_revision(const PlanState& state, double alternative_gain, double cost, bool emergency,
                                 const PlanParameters& parameters) {
    validate(parameters);
    if (!finite(alternative_gain) || alternative_gain < 0.0 || !finite(cost) || cost < 0.0) {
        throw std::invalid_argument("alternative_gain and cost must be finite and non-negative");
    }
    if (emergency) {
        return RevisionDecision{RevisionAction::EmergencyRevise, "emergency"};
    }
    if (state.evidence_against <= parameters.revision_threshold) {
        return RevisionDecision{RevisionAction::Continue, "evidence_below_threshold"};
    }
    if (alternative_gain <= cost) {
        return RevisionDecision{RevisionAction::Continue, "gain_not_above_cost"};
    }
    return RevisionDecision{RevisionAction::Revise, "evidence_and_gain_exceed_cost"};
}

PlanState revise_plan(const PlanState& state, const std::string& new_plan_id, const std::string& new_objective, int ply,
                      const std::string& reason, const PlanParameters& parameters) {
    validate(parameters);
    PlanState next;
    next.plan_id = new_plan_id;
    next.objective = new_objective;
    next.start_ply = ply;
    next.subgoal_total = 0;
    next.subgoal_done = 0;
    next.commitment = parameters.commitment_initial;
    next.evidence_for = 0.0;
    next.evidence_against = 0.0;
    next.investment = 0.0;
    next.revision_count = state.revision_count + 1;
    next.last_revision_reason = reason;
    return next;
}

double coherence_score(std::span<const PlanEvent> events) {
    long long positive = 0;
    long long negative = 0;
    long long total = 0;
    for (const PlanEvent event : events) {
        if (event == PlanEvent::Revision || event == PlanEvent::Emergency) {
            continue;
        }
        ++total;
        if (event == PlanEvent::Progress || event == PlanEvent::Support) {
            ++positive;
        } else if (event == PlanEvent::Contradiction) {
            ++negative;
        }
    }
    if (total == 0) {
        return 0.0;
    }
    return static_cast<double>(positive - negative) / static_cast<double>(total);
}

bool is_emergency(bool check_to_us, bool mate_threat, bool major_piece_loss) {
    return check_to_us || mate_threat || major_piece_loss;
}

} // namespace kadoka::plan_consistency
