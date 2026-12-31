#include "kadoka/game_discovery/discovery_episode.hpp"

#include <cmath>
#include <set>
#include <stdexcept>

namespace kadoka::game_discovery {

TabularRuleModel::TabularRuleModel(RuleBeliefConfig config) : config_(config) {
    // 不正な設定は、最初の観測ではなく構築時に拒否する。
    (void)RuleBelief(config_);
}

RulePrediction TabularRuleModel::predict(const std::string& state_key, const std::string& action) const {
    const auto found = beliefs_.find({state_key, action});
    const RuleBelief belief = found == beliefs_.end() ? RuleBelief(config_) : found->second;
    // 情報利得の式は仮のもの（#328）。
    return {belief.probability_legal(), 1.0 / (1.0 + static_cast<double>(belief.evidence_count()))};
}

void TabularRuleModel::learn(const std::string& state_key, const std::string& action, bool legal,
                             EvaluationPhase phase) {
    if (!allows_belief_update(phase))
        throw std::logic_error("Frozen段階では規則モデルを更新できません");
    RuleBelief& belief = beliefs_.try_emplace({state_key, action}, config_).first->second;
    // 合法の予測は事後平均0.5以上とする（#328）。
    belief.observe(legal, belief.probability_legal() >= 0.5, phase);
}

EpisodeResult run_episode(IDiscoveryEnvironment& environment, IRuleModel& rules, IStrategy& strategy,
                          const EpisodeOptions& options, DiscoveryCostLedger& ledger) {
    if (options.max_interactions == 0 || options.model_version.empty())
        throw std::invalid_argument("相互作用の上限とモデル版が必要です");
    // 対局後の整理は対局ではないため、consolidate_records だけで行う。
    if (options.phase == EvaluationPhase::BetweenGameConsolidation)
        throw std::invalid_argument("対局後の整理段階ではエピソードを実行できません");

    const bool legality_hidden = hidden_rule_items(environment.knowledge_level()).legality;
    const bool may_learn = allows_belief_update(options.phase);
    EpisodeResult result;
    std::string current_state;
    std::set<std::string> rejected;

    while (result.interactions < options.max_interactions && !result.terminal) {
        const DiscoveryObservation observation = environment.observe();
        // R0は合法手が必須、R1以上で合法手が見えるのは情報漏れとして拒否する。
        if (observation.legal_actions.has_value() == legality_hidden)
            throw std::invalid_argument("観測の合法手が知識段階に反しています");
        if (observation.state_key != current_state) {
            current_state = observation.state_key;
            rejected.clear();
        }

        const auto& candidates = legality_hidden ? observation.action_vocabulary : *observation.legal_actions;
        std::optional<std::string> chosen;
        RulePrediction chosen_prediction{1.0, 0.0};
        double chosen_value = 0.0;
        double chosen_score = 0.0;
        for (const std::string& action : candidates) {
            if (rejected.count(action) != 0)
                continue;
            RulePrediction prediction{1.0, 0.0};
            if (legality_hidden) {
                prediction = rules.predict(current_state, action);
                ledger.add_compute(ComputeCategory::LegalityInference, 1.0);
            }
            const double value = strategy.win_value(current_state, action);
            ledger.add_compute(ComputeCategory::StrategyEvaluation, 1.0);
            const double score = score_action(
                {value, prediction.information_gain, 1.0 - prediction.legal_probability, 0.0}, options.mode);
            if (!chosen || score > chosen_score) {
                chosen = action;
                chosen_prediction = prediction;
                chosen_value = value;
                chosen_score = score;
            }
        }
        if (!chosen) {
            result.stuck = true;
            break;
        }

        const ActionFeedback feedback = environment.step(*chosen);
        if (!std::isfinite(feedback.reward))
            throw std::invalid_argument("報酬は有限値が必要です");
        ++result.interactions;
        ledger.add_interaction();

        DiscoveryRecord record;
        record.observation = current_state;
        record.proposed_action = *chosen;
        record.actual_legal = feedback.legal;
        record.strategic_value = chosen_value;
        record.model_version = options.model_version;
        if (legality_hidden) {
            const double probability = chosen_prediction.legal_probability;
            record.predicted_legal = probability >= 0.5; // 予測の境界。#328
            record.confidence = probability >= 0.5 ? probability : 1.0 - probability;
            record.information_gain = chosen_prediction.information_gain;
        } else {
            record.confidence = 1.0;
        }
        record.contradiction = is_contradiction(record.predicted_legal, record.actual_legal);
        validate_record(record);
        result.records.push_back(std::move(record));

        if (legality_hidden && may_learn) {
            rules.learn(current_state, *chosen, feedback.legal, options.phase);
            ledger.add_compute(ComputeCategory::LearningUpdate, 1.0);
        }
        if (!feedback.legal) {
            ++result.illegal_attempts;
            rejected.insert(*chosen);
            continue;
        }
        // 合法に進んだ局面では、同じ識別子へ戻っても除外を持ち越さない。
        rejected.clear();
        result.total_reward += feedback.reward;
        result.terminal = feedback.terminal;
        ledger.mark_milestone("first_legal_action");
        if (feedback.terminal && feedback.reward > 0.0)
            ledger.mark_milestone("first_win");
        if (may_learn) {
            strategy.learn(current_state, *chosen, feedback.reward, feedback.terminal);
            ledger.add_compute(ComputeCategory::LearningUpdate, 1.0);
        }
    }
    return result;
}

ConsolidationReport consolidate_records(const std::vector<DiscoveryRecord>& records, IRuleModel& rules,
                                        DiscoveryCostLedger& ledger) {
    for (const DiscoveryRecord& record : records)
        validate_record(record);
    ConsolidationReport report;
    for (const DiscoveryRecord& record : records) {
        if (!record.predicted_legal || !record.actual_legal)
            continue;
        const bool predicted = rules.predict(record.observation, record.proposed_action).legal_probability >= 0.5;
        report.contradictions += predicted != *record.actual_legal ? 1 : 0;
        rules.learn(record.observation, record.proposed_action, *record.actual_legal,
                    EvaluationPhase::BetweenGameConsolidation);
        ledger.add_compute(ComputeCategory::LearningUpdate, 1.0);
        ++report.applied;
    }
    return report;
}

} // namespace kadoka::game_discovery
