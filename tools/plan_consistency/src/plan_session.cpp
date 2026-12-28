#include "kadoka/plan_consistency/plan_session.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kadoka::plan_consistency {

namespace {

/* {"責務": {"completed": "中間目標があり全て達成済みかを判定する"}, "引数": {"plan": "計画"}, "戻り値": {"done": "達成なら true"}} */
bool completed(const PlanState& plan) {
    return !plan.subgoals.empty() &&
           std::all_of(plan.subgoals.begin(), plan.subgoals.end(), [](const Subgoal& goal) { return goal.achieved; });
}

/* {"責務": {"reason_name": "改訂の理由の表記を返す"}, "引数": {"reason": "理由"}, "戻り値": {"name": "表記"}} */
const char* reason_name(RevisionReason reason) {
    constexpr std::array names{"none", "completed", "infeasible", "evidence", "emergency"};
    return names.at(static_cast<std::size_t>(reason));
}

/* {"責務": {"tag_name": "tag の表記（Issue #375）を返す"}, "引数": {"tag": "tag"}, "戻り値": {"name": "表記"}} */
const char* tag_name(MoveTag tag) {
    constexpr std::array names{"PLAN_PROGRESS",      "PLAN_SUPPORT",  "PLAN_NEUTRAL",
                               "PLAN_CONTRADICTION", "PLAN_REVISION", "EMERGENCY"};
    return names.at(static_cast<std::size_t>(tag));
}

/* {"責務": {"quoted": "JSON の文字列に変換する"}, "引数": {"text": "UTF-8 の文字列"}, "戻り値": {"json": "引用符つきの文字列"}} */
std::string quoted(std::string_view text) {
    std::string out = "\"";
    for (const char raw : text) {
        const auto ch = static_cast<unsigned char>(raw);
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += raw;
        } else if (ch < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(ch));
            out += buffer;
        } else {
            out += raw;
        }
    }
    return out + "\"";
}

/* {"責務": {"segments_of": "記録を同じ計画の区間に分ける"}, "引数": {"records": "記録の列"}, "戻り値": {"segments": "区間の列"}} */
std::vector<PlanSegment> segments_of(std::span<const PlyRecord> records) {
    std::vector<std::string> ids;
    ids.reserve(records.size());
    for (const PlyRecord& record : records)
        ids.push_back(record.plan_id);
    return segment_by_plan(ids);
}

} // namespace

MoveTag classify_move_tag(const CandidateEffect& effect, bool revised, bool emergency) {
    static_cast<void>(plan_consistency(effect));
    if (emergency)
        return MoveTag::Emergency;
    if (revised)
        return MoveTag::Revision;
    const double advance = effect.goal_progress + effect.subgoal_progress;
    const double support = effect.structural_alignment + effect.future_plan_enablement;
    if (effect.contradiction > advance + support)
        return MoveTag::Contradiction;
    if (advance > 0.0)
        return MoveTag::Progress;
    return support > 0.0 ? MoveTag::Support : MoveTag::Neutral;
}

PlanSession::PlanSession(SessionConfig config, PlanState initial) : config_(config), plan_(std::move(initial)) {
    validate_plan(plan_);
}

Decision PlanSession::decide(const Turn& turn) const {
    Decision decision;
    decision.ply = records_.size();
    if (turn.cancelled) {
        decision.stop = StopReason::Cancelled;
        return decision;
    }
    if (turn.candidates.empty())
        return decision;

    decision.emergency = config_.emergency_guard && is_emergency(turn.emergency, config_.emergency_threshold_cp);
    if (turn.alternative) {
        const Alternative& alternative = *turn.alternative;
        validate_plan(alternative.plan);
        const double cost = plan_switch_cost(alternative.cost);
        if (completed(plan_)) {
            decision.reason = RevisionReason::Completed;
        } else if (infeasible_) {
            decision.reason = RevisionReason::Infeasible;
        } else if (config_.allow_revision) {
            const double scale = config_.commitment_scaling ? 0.5 + plan_.commitment : 1.0;
            const RevisionDecision revision = decide_revision(plan_, alternative.margin, cost, config_.score,
                                                              config_.revision_threshold * scale, decision.emergency);
            if (revision == RevisionDecision::Revise)
                decision.reason = RevisionReason::Evidence;
            else if (revision == RevisionDecision::EmergencyRevise)
                decision.reason = RevisionReason::Emergency;
        }
        if (decision.reason != RevisionReason::None) {
            decision.next_plan = revise_plan(plan_, alternative.plan);
            // 達成した計画の準備は回収済みのため、放棄には数えない
            if (decision.reason != RevisionReason::Completed)
                decision.abandoned_investment = alternative.cost.abandoned_investment;
        }
    }

    const bool revised = decision.next_plan.has_value();
    std::vector<CandidateInput> inputs;
    inputs.reserve(turn.candidates.size());
    for (const TurnCandidate& candidate : turn.candidates) {
        // 改訂する手番は新しい計画への寄与で比べる。乗り換えの費用は改訂の判定で支払い済み
        inputs.push_back({candidate.board_value, revised ? candidate.next_effect : candidate.effect,
                          revised ? SwitchCostParts{} : candidate.switch_cost});
    }
    decision.stop = StopReason::Chosen;
    decision.index = select_plan_candidate(inputs, config_.score, decision.emergency);
    const CandidateInput& chosen = inputs[decision.index];
    decision.move = turn.candidates[decision.index].move;
    decision.score = candidate_score(chosen, config_.score, decision.emergency);
    decision.consistency = plan_consistency(chosen.effect);
    decision.tag = classify_move_tag(chosen.effect, revised, decision.emergency);
    return decision;
}

void PlanSession::commit(const Decision& decision, const Outcome& outcome) {
    if (decision.stop != StopReason::Chosen || decision.ply != records_.size())
        throw std::logic_error("commit できるのは直前の着手の判断だけです");
    PlanState next = decision.next_plan ? *decision.next_plan : plan_;
    const double before = subgoal_progress(next);
    std::int32_t successes = 0;
    for (Subgoal& goal : next.subgoals) {
        const auto& achieved = outcome.achieved_subgoals;
        if (!goal.achieved && std::find(achieved.begin(), achieved.end(), goal.id) != achieved.end()) {
            goal.achieved = true;
            ++successes;
        }
    }
    next.progress = subgoal_progress(next);
    next.evidence_for += outcome.evidence_for;
    next.evidence_against += outcome.evidence_against;
    CommitmentSignals signals;
    signals.progress_gain = std::max(0.0, next.progress - before);
    signals.successful_subgoals = successes;
    signals.opponent_resistance = outcome.opponent_resistance;
    signals.tactical_refutation = outcome.tactical_refutation;
    signals.eval_drop_cp = outcome.eval_drop_cp;
    signals.plies_elapsed = 1;
    next.commitment = update_commitment(next.commitment, signals, config_.commitment);
    validate_plan(next);

    records_.push_back({decision.ply, next.plan_id, decision.move, decision.tag, decision.reason, decision.consistency,
                        next.progress, next.commitment, decision.abandoned_investment});
    plan_ = std::move(next);
    infeasible_ = outcome.infeasible;
}

TrajectoryMetrics measure_trajectory(std::span<const PlyRecord> records) {
    TrajectoryMetrics metrics;
    std::vector<MoveTag> tags;
    for (const PlyRecord& record : records) {
        tags.push_back(record.tag);
        metrics.abandoned_investment += record.abandoned_investment;
    }
    metrics.coherence = summarize_coherence(tags);
    const std::vector<PlanSegment> segments = segments_of(records);
    if (segments.empty())
        return metrics;
    metrics.average_plan_duration = average_plan_duration(segments);
    double done = 0.0;
    double justified = 0.0;
    double returned = 0.0;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (records[segments[i].start_ply + segments[i].length - 1].progress >= 1.0)
            done += 1.0;
        if (i > 0 && records[segments[i].start_ply].reason != RevisionReason::None)
            justified += 1.0;
        if (i > 1 && segments[i].plan_id == segments[i - 2].plan_id)
            returned += 1.0;
    }
    metrics.plan_completion_rate = done / static_cast<double>(segments.size());
    if (segments.size() > 1) {
        const auto switches = static_cast<double>(segments.size() - 1);
        metrics.justified_revision_rate = justified / switches;
        metrics.unnecessary_switch_rate = returned / switches;
    }
    return metrics;
}

std::string render_timeline(std::span<const PlyRecord> records) {
    std::string text;
    for (const PlanSegment& segment : segments_of(records)) {
        const PlyRecord& first = records[segment.start_ply];
        text += std::string(segment.start_ply, ' ') + std::string(segment.length, '=') + " " + segment.plan_id;
        if (first.reason != RevisionReason::None)
            text += std::string(" [revision: ") + reason_name(first.reason) + "]";
        for (std::size_t i = segment.start_ply; i < segment.start_ply + segment.length; ++i) {
            if (records[i].tag == MoveTag::Emergency)
                text += " [EMERGENCY ply " + std::to_string(records[i].ply) + "]";
        }
        text += '\n';
    }
    return text;
}

std::string plan_segment_dataset(std::string_view game_id, std::span<const PlyRecord> records) {
    if (game_id.empty())
        throw std::invalid_argument("game_id は空にできません");
    std::string text;
    const std::vector<PlanSegment> segments = segments_of(records);
    for (std::size_t s = 0; s < segments.size(); ++s) {
        for (std::size_t i = segments[s].start_ply; i < segments[s].start_ply + segments[s].length; ++i) {
            const PlyRecord& record = records[i];
            text += "{\"game_id\":" + quoted(game_id) + ",\"ply\":" + std::to_string(record.ply) +
                    ",\"segment\":" + std::to_string(s) + ",\"plan_id\":" + quoted(record.plan_id) +
                    ",\"move\":" + quoted(record.move) + ",\"tag\":" + quoted(tag_name(record.tag)) +
                    ",\"revision\":" + quoted(reason_name(record.reason)) + "}\n";
        }
    }
    return text;
}

} // namespace kadoka::plan_consistency
