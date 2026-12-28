#include "kadoka/plan_consistency/plan_reference.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::plan_consistency {

std::vector<PlanTemplate> handcrafted_templates() {
    // 列の順: 識別子, 目的, 領域, 中間目標, 必要な事実, 阻害の事実, 危険の事実, 価値（仮の値 #375）, 想定寿命（仮の値 #375）
    return {
        {"king_head_attack",
         "玉頭を攻める",
         "king_head",
         {"advance_pawn", "add_attacker"},
         {"opponent_king_exposed", "attacker_available"},
         {},
         {"own_king_weak"},
         0.8,
         10},
        {"right_side_breakthrough",
         "右辺から突破する",
         "right_side",
         {"advance_pawn", "open_file"},
         {"rook_on_right", "pawn_can_advance"},
         {"right_side_locked"},
         {"own_king_right"},
         0.7,
         10},
        {"rook_exchange",
         "飛車交換へ持ち込む",
         "center",
         {"face_rooks", "trade_rook"},
         {"rooks_can_face"},
         {},
         {"drop_holes_in_camp"},
         0.6,
         5},
        {"push_target_pawn",
         "特定の歩を前進させる",
         "right_side",
         {"support_pawn", "advance_pawn"},
         {"pawn_can_advance"},
         {},
         {},
         0.4,
         5},
        {"seal_bishop",
         "相手の角を封じる",
         "bishop_line",
         {"block_diagonal"},
         {"bishop_line_blockable"},
         {"bishops_off_board"},
         {},
         0.5,
         10},
        {"castle_king",
         "自玉を特定陣形へ移す",
         "own_camp",
         {"move_king", "set_guards"},
         {"castle_available"},
         {"own_king_in_check"},
         {},
         0.5,
         20},
        {"endgame_transition",
         "終盤への移行を狙う",
         "whole_board",
         {"trade_pieces", "keep_king_safe"},
         {"material_advantage"},
         {},
         {"own_king_weak"},
         0.6,
         20},
    };
}

std::optional<HierarchicalPlan> build_grand_plan(const std::string& grand_id, const std::string& objective,
                                                 std::span<const std::string> plan_ids,
                                                 std::span<const PlanTemplate> templates, const PositionFacts& facts,
                                                 std::int32_t start_ply) {
    const std::vector<PlanCandidate> candidates = generate_plan_candidates(templates, facts, kReferenceRiskWeight);
    HierarchicalPlan hierarchy{grand_id, objective, {}, 0};
    std::optional<std::size_t> first;
    for (const std::string& id : plan_ids) {
        const auto found = std::find_if(templates.begin(), templates.end(),
                                        [&](const PlanTemplate& item) { return item.plan_id == id; });
        if (found == templates.end())
            throw std::invalid_argument("未知の plan_id です: " + id);
        PlanCandidate candidate;
        candidate.plan_id = id;
        for (const PlanCandidate& item : candidates) {
            if (item.plan_id == id) {
                candidate = item;
                if (!first)
                    first = hierarchy.plans.size();
            }
        }
        hierarchy.plans.push_back(start_plan_state(*found, candidate, start_ply));
    }
    hierarchy.active_index = first.value_or(0);
    validate_hierarchy(hierarchy);
    if (!first)
        return std::nullopt;
    return hierarchy;
}

HierarchicalPlan advance_grand_plan(const HierarchicalPlan& hierarchy) {
    validate_hierarchy(hierarchy);
    HierarchicalPlan next = hierarchy;
    const std::vector<Subgoal>& goals = next.plans[next.active_index].subgoals;
    const bool done =
        !goals.empty() && std::all_of(goals.begin(), goals.end(), [](const Subgoal& goal) { return goal.achieved; });
    if (done && next.active_index + 1 < next.plans.size())
        ++next.active_index;
    return next;
}

std::array<PureReference, 6> pure_references() {
    SessionConfig consistency;
    consistency.score.switch_cost_weight = 0.0;
    consistency.allow_revision = false;

    // 固執の極端を観測するため、緊急の保護と反証の改訂を外す
    SessionConfig commitment;
    commitment.score.switch_cost_weight = 0.0;
    commitment.allow_revision = false;
    commitment.emergency_guard = false;

    SessionConfig switch_cost;
    switch_cost.score.consistency_weight = 0.0;
    switch_cost.commitment_scaling = false;

    SessionConfig hierarchical;
    hierarchical.allow_revision = false;

    SessionConfig revision;
    revision.commitment_scaling = false;

    // 盤面だけで選び、計画は観測と集計にだけ使う
    SessionConfig coherence;
    coherence.score = {0.0, 0.0};
    coherence.allow_revision = false;

    return {{{"pure_plan_consistency_v1", consistency},
             {"pure_plan_commitment_v1", commitment},
             {"pure_plan_switch_cost_v1", switch_cost},
             {"pure_hierarchical_plan_v1", hierarchical, true},
             {"pure_plan_revision_v1", revision},
             {"pure_strategic_coherence_v1", coherence}}};
}

AntiCommitmentResult run_anti_commitment(const SessionConfig& config, const AntiCommitmentScenario& scenario) {
    PlanState initial;
    initial.plan_id = "plan_a";
    PlanSession session(config, initial);
    PlanState counter_plan;
    counter_plan.plan_id = "plan_b";
    AntiCommitmentResult result;
    const CandidateEffect forward{1.0, 0.0, 0.0, 0.0, 0.0};
    const CandidateEffect against{0.0, 0.0, 0.0, 0.0, 1.0};
    for (std::size_t ply = 0; ply < scenario.plies; ++ply) {
        const bool countered = ply >= scenario.counter_ply;
        const bool on_a = session.plan().plan_id == "plan_a";
        const double follow_value = countered && on_a ? -scenario.counter_loss_cp : -scenario.plan_bonus_cp;
        Turn turn;
        turn.candidates = {{"follow_plan", follow_value, forward, forward, {}},
                           {"best_board", 0.0, against, against, {0.5, 0.0, 0.0, 0.0}}};
        if (countered && on_a)
            turn.alternative = Alternative{counter_plan, scenario.counter_loss_cp, {0.5, 0.0, 0.0, 0.0}};
        const Decision decision = session.decide(turn);
        Outcome outcome;
        const bool exploited =
            countered && decision.move == "follow_plan" && session.plan().plan_id == "plan_a" && !decision.next_plan;
        if (countered && on_a && !decision.next_plan) {
            outcome.evidence_against = scenario.evidence_per_ply;
            outcome.opponent_resistance = 1.0;
        }
        if (exploited) {
            result.stubbornness_loss_cp += scenario.counter_loss_cp;
            ++result.exploited_plies;
        }
        session.commit(decision, outcome);
    }
    result.metrics = measure_trajectory(session.records());
    return result;
}

} // namespace kadoka::plan_consistency
