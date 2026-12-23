#include "kadoka/expert_iteration/expert_iteration.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::expert_iteration {
namespace {

constexpr double kProbabilitySumTolerance = 1e-6;

/*
{
  "責務": "require_finite_in_unit_interval: 値が有限で0以上1以下であることを検証する",
  "処理": [
    "1: 値が有限かを確認する",
    "2: 0以上1以下の範囲かを確認する"
  ],
  "引数": {
    "value": "検査する値",
    "name": "エラーメッセージに含める項目名"
  },
  "戻り値": "なし",
  "エラー": "範囲外または非有限値ならstd::invalid_argument",
  "副作用": "なし"
}
*/
void require_finite_in_unit_interval(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
}

/*
{
  "責務": "require_finite_non_negative: 値が有限で0以上であることを検証する",
  "処理": [
    "1: 値が有限かを確認する",
    "2: 0以上かを確認する"
  ],
  "引数": {
    "value": "検査する値",
    "name": "エラーメッセージに含める項目名"
  },
  "戻り値": "なし",
  "エラー": "負または非有限値ならstd::invalid_argument",
  "副作用": "なし"
}
*/
void require_finite_non_negative(const double value, const std::string_view name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and non-negative");
}

/*
{
  "責務": "require_distribution_pair: 生徒logitsと教師分布の長さ・値を検証する",
  "処理": [
    "1: 両配列が空でなく同じ長さかを確認する",
    "2: logitsが全て有限かを確認する",
    "3: 教師分布が非負の有限値で合計1（許容誤差内）かを確認する"
  ],
  "引数": {
    "student_logits": "生徒の対数値",
    "teacher_probabilities": "教師分布"
  },
  "戻り値": "なし",
  "エラー": "不正ならstd::invalid_argument",
  "副作用": "なし"
}
*/
void require_distribution_pair(std::span<const double> student_logits, std::span<const double> teacher_probabilities) {
    if (student_logits.empty() || student_logits.size() != teacher_probabilities.size())
        throw std::invalid_argument("student logits and teacher probabilities must be non-empty and equal in size");
    double sum = 0.0;
    for (const double logit : student_logits) {
        if (!std::isfinite(logit))
            throw std::invalid_argument("student logits must be finite");
    }
    for (const double probability : teacher_probabilities) {
        if (!std::isfinite(probability) || probability < 0.0)
            throw std::invalid_argument("teacher probabilities must be finite and non-negative");
        sum += probability;
    }
    if (std::abs(sum - 1.0) > kProbabilitySumTolerance)
        throw std::invalid_argument("teacher probabilities must sum to 1");
}

/*
{
  "責務": "require_cycle_config: 循環学習の停止条件の値を検証する",
  "処理": [
    "1: max_roundsとpatienceが1以上かを確認する",
    "2: agreement_goalが[0,1]かを確認する",
    "3: min_agreement_gainが0以上の有限値かを確認する"
  ],
  "引数": {
    "config": "検査する停止条件"
  },
  "戻り値": "なし",
  "エラー": "不正ならstd::invalid_argument",
  "副作用": "なし"
}
*/
void require_cycle_config(const CycleConfig& config) {
    if (config.max_rounds == 0)
        throw std::invalid_argument("max_rounds must be at least 1");
    if (config.patience == 0)
        throw std::invalid_argument("patience must be at least 1");
    require_finite_in_unit_interval(config.agreement_goal, "agreement_goal");
    require_finite_non_negative(config.min_agreement_gain, "min_agreement_gain");
}

} // namespace

std::vector<SoftTarget> build_teacher_targets(std::span<const TeacherObservation> observations,
                                              const TeacherTargetPolicy& policy) {
    if (!std::isfinite(policy.temperature) || policy.temperature <= 0.0)
        throw std::invalid_argument("temperature must be finite and greater than 0");
    require_finite_in_unit_interval(policy.min_confidence, "min_confidence");

    // 局面ごとに、指し手の信頼度つき訪問数と生の訪問数合計を集計する。std::mapで順序を固定する。
    struct Accumulator {
        std::map<std::string, double> weighted_visits;
        std::uint64_t raw_total = 0;
    };
    std::map<std::string, Accumulator> by_position;

    for (const auto& observation : observations) {
        if (observation.position_key.empty())
            throw std::invalid_argument("teacher observation requires a position key");
        require_finite_in_unit_interval(observation.confidence, "confidence");
        for (const auto& visit : observation.visits) {
            if (visit.move.empty())
                throw std::invalid_argument("teacher visit requires a move");
        }
        // 信頼度が閾値未満の観測は集計から除く。
        if (observation.confidence < policy.min_confidence)
            continue;

        auto& accumulator = by_position[observation.position_key];
        for (const auto& visit : observation.visits) {
            accumulator.raw_total += visit.visits;
            accumulator.weighted_visits[visit.move] += static_cast<double>(visit.visits) * observation.confidence;
        }
    }

    std::vector<SoftTarget> targets;
    targets.reserve(by_position.size());
    for (const auto& [position_key, accumulator] : by_position) {
        if (accumulator.raw_total < policy.min_total_visits)
            continue;

        // 重みが0の手は分布に含めない。
        std::vector<std::pair<std::string, double>> candidates;
        for (const auto& [move, weighted] : accumulator.weighted_visits) {
            if (weighted > 0.0)
                candidates.emplace_back(move, weighted);
        }
        if (candidates.empty())
            continue;

        // 温度付き重みを対数空間で最大値を引いてから指数化し、オーバーフローを避ける。
        std::vector<double> scaled_logs;
        scaled_logs.reserve(candidates.size());
        double max_log = -std::numeric_limits<double>::infinity();
        double weight_total = 0.0;
        for (const auto& [move, weighted] : candidates) {
            const double scaled = std::log(weighted) / policy.temperature;
            scaled_logs.push_back(scaled);
            max_log = std::max(max_log, scaled);
            weight_total += weighted;
        }

        SoftTarget target;
        target.position_key = position_key;
        target.weight = weight_total;
        double normalizer = 0.0;
        std::vector<double> exponentials;
        exponentials.reserve(scaled_logs.size());
        for (const double scaled : scaled_logs) {
            const double value = std::exp(scaled - max_log);
            exponentials.push_back(value);
            normalizer += value;
        }
        target.moves.reserve(candidates.size());
        target.probabilities.reserve(candidates.size());
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            target.moves.push_back(candidates[i].first);
            target.probabilities.push_back(exponentials[i] / normalizer);
        }
        targets.push_back(std::move(target));
    }
    return targets;
}

DistillationResult distill_policy_loss(std::span<const double> student_logits,
                                       std::span<const double> teacher_probabilities) {
    require_distribution_pair(student_logits, teacher_probabilities);

    // 最大値を引いて log-sum-exp を数値安定に求める。
    const double max_logit = *std::max_element(student_logits.begin(), student_logits.end());
    double exponential_sum = 0.0;
    for (const double logit : student_logits)
        exponential_sum += std::exp(logit - max_logit);
    const double log_normalizer = max_logit + std::log(exponential_sum);

    double teacher_sum = 0.0;
    for (const double probability : teacher_probabilities)
        teacher_sum += probability;

    DistillationResult result;
    result.gradient.reserve(student_logits.size());
    for (std::size_t i = 0; i < student_logits.size(); ++i) {
        const double log_probability = student_logits[i] - log_normalizer;
        const double probability = std::exp(log_probability);
        // 教師が0の手は交差エントロピーに寄与しない。
        if (teacher_probabilities[i] > 0.0)
            result.loss -= teacher_probabilities[i] * log_probability;
        result.gradient.push_back(probability * teacher_sum - teacher_probabilities[i]);
    }
    return result;
}

bool top1_agrees(std::span<const double> student_logits, std::span<const double> teacher_probabilities) {
    require_distribution_pair(student_logits, teacher_probabilities);
    const auto student_best =
        std::distance(student_logits.begin(), std::max_element(student_logits.begin(), student_logits.end()));
    const auto teacher_best = std::distance(
        teacher_probabilities.begin(), std::max_element(teacher_probabilities.begin(), teacher_probabilities.end()));
    return student_best == teacher_best;
}

DistillationBatchSummary summarize_distillation(std::span<const DistillationExample> examples) {
    DistillationBatchSummary summary;
    double loss_sum = 0.0;
    double agreement_sum = 0.0;
    for (const auto& example : examples) {
        require_finite_non_negative(example.weight, "distillation weight");
        const DistillationResult result = distill_policy_loss(example.student_logits, example.teacher_probabilities);
        loss_sum += example.weight * result.loss;
        agreement_sum +=
            example.weight * (top1_agrees(example.student_logits, example.teacher_probabilities) ? 1.0 : 0.0);
        summary.total_weight += example.weight;
    }
    if (summary.total_weight > 0.0) {
        summary.mean_loss = loss_sum / summary.total_weight;
        summary.top1_agreement = agreement_sum / summary.total_weight;
    }
    return summary;
}

CycleAction decide_next_action(const CycleState& state, const CycleConfig& config) {
    if (config.max_rounds == 0)
        throw std::invalid_argument("max_rounds must be at least 1");
    if (config.patience == 0)
        throw std::invalid_argument("patience must be at least 1");
    if (state.completed_rounds >= config.max_rounds)
        return CycleAction::stop_max_rounds;
    if (state.best_agreement && *state.best_agreement >= config.agreement_goal)
        return CycleAction::stop_goal_reached;
    if (state.stalled_rounds >= config.patience)
        return CycleAction::stop_stalled;
    return CycleAction::continue_round;
}

CycleState record_round(CycleState state, const RoundReport& report, const CycleConfig& config) {
    require_finite_in_unit_interval(report.agreement, "agreement");
    require_finite_non_negative(config.min_agreement_gain, "min_agreement_gain");

    ++state.completed_rounds;
    const bool enough_targets = report.new_targets >= config.min_new_targets;
    const bool improved =
        !state.best_agreement.has_value() || (report.agreement > *state.best_agreement &&
                                              report.agreement - *state.best_agreement >= config.min_agreement_gain);
    if (!state.best_agreement.has_value() || report.agreement > *state.best_agreement)
        state.best_agreement = report.agreement;

    if (enough_targets && improved)
        state.stalled_rounds = 0;
    else
        ++state.stalled_rounds;
    return state;
}

ExpertIterationResult run_expert_iteration(TeacherDataSource& source, StudentTrainer& trainer,
                                           const CycleConfig& config) {
    require_cycle_config(config);

    ExpertIterationResult result;
    CycleState state;
    for (;;) {
        const CycleAction action = decide_next_action(state, config);
        if (action != CycleAction::continue_round) {
            result.stop_reason = action;
            break;
        }
        const std::vector<TeacherObservation> observations = source.collect(state);
        const std::vector<SoftTarget> targets = build_teacher_targets(observations, config.target_policy);
        const double agreement = trainer.train_and_evaluate(targets, state);
        const RoundReport report{targets.size(), agreement};
        state = record_round(state, report, config);
        result.rounds.push_back(report);
    }
    result.final_state = state;
    return result;
}

} // namespace kadoka::expert_iteration
