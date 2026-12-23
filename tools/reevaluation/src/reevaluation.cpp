#include "kadoka/reevaluation/reevaluation.hpp"

#include "kadoka/reevaluation/uncertainty.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::reevaluation {

namespace {

/*
{
  "責務": "require_text: 文字列が空でないことを検証する",
  "引数": ["text: 検証する文字列", "message: 失敗時の説明"],
  "戻り値": "なし",
  "エラー": "空なら std::invalid_argument"
}
*/
void require_text(const std::string& text, const char* message) {
    if (text.empty())
        throw std::invalid_argument(message);
}

/*
{
  "責務": "require_unit: 値が有限で0以上1以下であることを検証する",
  "引数": ["value: 検証する値", "message: 失敗時の説明"],
  "戻り値": "なし",
  "エラー": "範囲外・非有限は std::invalid_argument"
}
*/
void require_unit(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(message);
}

} // namespace

void validate_request(const ReevaluationRequest& request) {
    require_text(request.game, "game is required");
    require_text(request.dataset_id, "dataset_id is required");
    require_text(request.dataset_revision, "dataset_revision is required");
    require_text(request.sample_id, "sample_id is required");
    require_text(request.state_key, "state_key is required");
    if (request.observed_action)
        require_text(*request.observed_action, "observed_action must not be empty");
    if (request.observed_value && !std::isfinite(*request.observed_value))
        throw std::invalid_argument("observed_value must be finite");
    if (request.evaluator_ids.size() < 2)
        throw std::invalid_argument("at least two evaluators are required");
    std::set<std::string> seen;
    for (const std::string& id : request.evaluator_ids) {
        require_text(id, "evaluator_id is required");
        if (!seen.insert(id).second)
            throw std::invalid_argument("evaluator_id must be unique");
    }
}

ReevaluationResult make_result(const ReevaluationRequest& request, std::vector<ReevaluationEvaluation> evaluations) {
    validate_request(request);
    const std::set<std::string> allowed(request.evaluator_ids.begin(), request.evaluator_ids.end());
    std::set<std::string> seen;
    for (const ReevaluationEvaluation& evaluation : evaluations) {
        if (!allowed.contains(evaluation.evaluator_id))
            throw std::invalid_argument("evaluation must belong to a requested evaluator");
        if (!seen.insert(evaluation.evaluator_id).second)
            throw std::invalid_argument("evaluation must not be duplicated");
        if (evaluation.action)
            require_text(*evaluation.action, "action must not be empty");
        if (evaluation.value && !std::isfinite(*evaluation.value))
            throw std::invalid_argument("value must be finite");
        if (evaluation.status == EvaluationStatus::completed) {
            if (!evaluation.action && !evaluation.value)
                throw std::invalid_argument("completed evaluation needs action or value");
            if (!evaluation.error.empty())
                throw std::invalid_argument("completed evaluation must not have error");
        } else {
            require_text(evaluation.error, "failed evaluation needs error");
        }
    }
    ReevaluationResult result;
    result.game = request.game;
    result.dataset_id = request.dataset_id;
    result.dataset_revision = request.dataset_revision;
    result.sample_id = request.sample_id;
    result.observed_action = request.observed_action;
    result.observed_value = request.observed_value;
    result.evaluations = std::move(evaluations);
    return result;
}

AgreementJudgement judge_agreement(const ReevaluationResult& result, const double value_tolerance) {
    if (!std::isfinite(value_tolerance) || value_tolerance < 0.0)
        throw std::invalid_argument("value_tolerance must be a finite non-negative value");

    std::vector<std::string> actions;
    std::vector<double> values;
    AgreementJudgement judgement;
    for (const ReevaluationEvaluation& evaluation : result.evaluations) {
        if (evaluation.status != EvaluationStatus::completed)
            continue;
        ++judgement.completed_count;
        if (evaluation.action)
            actions.push_back(*evaluation.action);
        if (evaluation.value)
            values.push_back(*evaluation.value);
    }

    /* 元の着手との一致は、完了した手が1件でもあれば判定する。 */
    if (result.observed_action && !actions.empty()) {
        const bool all_match = std::all_of(actions.begin(), actions.end(), [&](const std::string& action) {
            return action == *result.observed_action;
        });
        judgement.matches_observed_action = all_match;
    }

    if (judgement.completed_count < 2)
        return judgement;
    if (actions.size() < 2 && values.size() < 2)
        return judgement;

    bool actions_agree = true;
    if (actions.size() >= 2) {
        judgement.action_disagreement = action_disagreement(actions);
        actions_agree = std::all_of(actions.begin(), actions.end(),
                                    [&](const std::string& action) { return action == actions.front(); });
    }
    bool values_agree = true;
    if (values.size() >= 2) {
        const auto [low, high] = std::minmax_element(values.begin(), values.end());
        judgement.value_range = *high - *low;
        values_agree = judgement.value_range <= value_tolerance;
    }
    judgement.state = (actions_agree && values_agree) ? AgreementState::agreed : AgreementState::disagreed;
    return judgement;
}

WeightedPriorityCalculator::WeightedPriorityCalculator(const PriorityWeights weights) : weights_(weights) {
    if (!std::isfinite(weights.uncertainty) || !std::isfinite(weights.disagreement))
        throw std::invalid_argument("priority weights must be finite");
    if (weights.uncertainty < 0.0 || weights.disagreement < 0.0)
        throw std::invalid_argument("priority weights must not be negative");
    if (weights.uncertainty + weights.disagreement <= 0.0)
        throw std::invalid_argument("at least one priority weight must be positive");
}

double WeightedPriorityCalculator::priority(const ReevaluationSignals& signals) const {
    require_unit(signals.uncertainty, "uncertainty must be within [0, 1]");
    if (signals.disagreement)
        require_unit(*signals.disagreement, "disagreement must be within [0, 1]");
    if (signals.source_weight)
        require_unit(*signals.source_weight, "source_weight must be within [0, 1]");

    double numerator = weights_.uncertainty * signals.uncertainty;
    double denominator = weights_.uncertainty;
    if (signals.disagreement) {
        numerator += weights_.disagreement * *signals.disagreement;
        denominator += weights_.disagreement;
    }
    if (denominator <= 0.0)
        throw std::invalid_argument("no weighted evidence is available");
    const double base = numerator / denominator;
    const double weighted = base * signals.source_weight.value_or(1.0);
    return std::clamp(weighted, 0.0, 1.0);
}

} // namespace kadoka::reevaluation
