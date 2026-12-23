#include "kadoka/counterfactual/counterfactual_eval.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::counterfactual {
namespace {

// {
//   責務: [is_unit_interval: 値が有限で 0 以上 1 以下か判定する],
//   処理: [1: 有限性を確認する] [2: 0 以上 1 以下か確認する],
//   引数: [value: 判定する値],
//   戻り値: [範囲内なら真]
// }
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

// {
//   責務: [is_return_range: 推定の結果が有限で -1 以上 1 以下か判定する],
//   処理: [1: 有限性を確認する] [2: -1 以上 1 以下か確認する],
//   引数: [value: 判定する値],
//   戻り値: [範囲内なら真]
// }
bool is_return_range(const double value) {
    return std::isfinite(value) && value >= -1.0 && value <= 1.0;
}

} // namespace

void validate_evaluation(const CandidateEvaluation& evaluation) {
    if (evaluation.candidate_action.empty())
        throw std::invalid_argument("candidate_action must not be empty");
    if (evaluation.estimator.empty())
        throw std::invalid_argument("estimator must not be empty");
    if (!is_return_range(evaluation.estimated_return))
        throw std::invalid_argument("estimated_return must be finite and within [-1, 1]");
    // 不確かさは省略を許さない。無いものは学習材料にしない方針（#264）
    if (!evaluation.uncertainty.has_value())
        throw std::invalid_argument("uncertainty is required");
    if (!is_unit_interval(*evaluation.uncertainty))
        throw std::invalid_argument("uncertainty must be finite and within [0, 1]");
    if (!is_unit_interval(evaluation.confidence))
        throw std::invalid_argument("confidence must be finite and within [0, 1]");
    if (evaluation.search_budget == 0)
        throw std::invalid_argument("search_budget must be at least 1");
    // 事後結果は手番側から見た結果（1・0・-1）のみ受け付ける
    if (evaluation.hindsight_result.has_value()) {
        const int result = *evaluation.hindsight_result;
        if (result != -1 && result != 0 && result != 1)
            throw std::invalid_argument("hindsight_result must be one of -1, 0, 1");
    }
}

void validate_record(const CounterfactualRecord& record) {
    if (record.position_sfen.empty())
        throw std::invalid_argument("position_sfen must not be empty");
    validate_evaluation(record.observed_action);

    const auto& unplayed = record.unplayed_candidates;
    for (std::size_t i = 0; i < unplayed.size(); ++i) {
        validate_evaluation(unplayed[i]);
        // 実際に指した手を指さなかった候補として重複させない
        if (unplayed[i].candidate_action == record.observed_action.candidate_action)
            throw std::invalid_argument("unplayed candidate must differ from observed_action");
        // 指さなかった候補同士でも同じ手を重複させない
        for (std::size_t j = 0; j < i; ++j) {
            if (unplayed[j].candidate_action == unplayed[i].candidate_action)
                throw std::invalid_argument("unplayed candidates must not repeat the same action");
        }
    }
}

double counterfactual_weight(const CandidateEvaluation& evaluation) {
    validate_evaluation(evaluation);
    return evaluation.confidence / (1.0 + *evaluation.uncertainty);
}

UnplayedValue aggregate_unplayed_value(const CounterfactualRecord& record) {
    validate_record(record);

    UnplayedValue value;
    value.count = record.unplayed_candidates.size();
    double weighted_sum = 0.0;
    // 実際に指した手は含めず、指さなかった候補だけを重み付きで合算する
    for (const auto& candidate : record.unplayed_candidates) {
        const double weight = counterfactual_weight(candidate);
        value.total_weight += weight;
        weighted_sum += weight * candidate.estimated_return;
    }

    // 重みの合計が 0 のときは平均を作れないため、値なしとする
    if (value.total_weight > 0.0) {
        value.has_value = true;
        value.weighted_return = weighted_sum / value.total_weight;
    }
    return value;
}

void validate_target_config(const TargetConfig& config) {
    if (!is_unit_interval(config.min_confidence))
        throw std::invalid_argument("min_confidence must be finite and within [0, 1]");
    if (!is_unit_interval(config.max_uncertainty))
        throw std::invalid_argument("max_uncertainty must be finite and within [0, 1]");
    if (config.min_search_budget == 0)
        throw std::invalid_argument("min_search_budget must be at least 1");
}

TargetConversion to_training_targets(const CounterfactualRecord& record, const TargetConfig& config) {
    validate_target_config(config);
    validate_record(record);

    TargetConversion conversion;
    for (const auto& candidate : record.unplayed_candidates) {
        // 採用条件: 信頼度は下限以上かつ 0 より大きい、不確かさは上限以下、探索量は下限以上
        const bool confident = candidate.confidence > 0.0 && candidate.confidence >= config.min_confidence;
        const bool certain_enough = *candidate.uncertainty <= config.max_uncertainty;
        const bool searched_enough = candidate.search_budget >= config.min_search_budget;
        if (!(confident && certain_enough && searched_enough)) {
            conversion.rejected += 1;
            continue;
        }

        CounterfactualTarget target;
        target.position_sfen = record.position_sfen;
        target.candidate_action = candidate.candidate_action;
        target.estimator = candidate.estimator;
        // 教師の値は推定の結果そのもの。事後の実績は使わない
        target.target_return = candidate.estimated_return;
        target.uncertainty = *candidate.uncertainty;
        target.weight = counterfactual_weight(candidate);
        target.source = kSourceCounterfactual;
        conversion.targets.push_back(target);
    }
    return conversion;
}

} // namespace kadoka::counterfactual
