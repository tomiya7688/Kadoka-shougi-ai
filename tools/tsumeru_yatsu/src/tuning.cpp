#include "kadoka/tsumeru/tuning.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::tsumeru {

// {
//   責務: [validate_policy: 調整閾値と上下限が矛盾しないことを検査する],
//   処理: [
//     1: 閾値が0から1の範囲で、lower が raise 以下であることを確認する,
//     2: 倍率が増加は1超、減少は1未満であり、分母が0でないことを確認する,
//     3: 上下限が正しい順序であることを確認する
//   ],
//   引数: [policy: 検査対象の調整方針],
//   戻り値: []
//   エラー: [std::invalid_argument: 矛盾する方針]
// }
static void validate_policy(const TuningPolicy& policy) {
    if (policy.raise_unknown_rate < 0.0 || policy.raise_unknown_rate > 1.0 || policy.lower_unknown_rate < 0.0 ||
        policy.lower_unknown_rate > 1.0 || policy.lower_unknown_rate > policy.raise_unknown_rate)
        throw std::invalid_argument("unknown rate thresholds are invalid");
    if (policy.raise_denominator == 0 || policy.lower_denominator == 0)
        throw std::invalid_argument("scale denominator must be positive");
    if (policy.raise_numerator <= policy.raise_denominator)
        throw std::invalid_argument("raise scale must be greater than 1");
    if (policy.lower_numerator >= policy.lower_denominator)
        throw std::invalid_argument("lower scale must be less than 1");
    if (policy.min_node_budget == 0 || policy.min_node_budget > policy.max_node_budget)
        throw std::invalid_argument("node budget bounds are invalid");
    if (policy.min_depth_limit < 1 || policy.min_depth_limit > policy.max_depth_limit)
        throw std::invalid_argument("depth limit bounds are invalid");
}

// {
//   責務: [validate_config: 現在の設定が上下限の内側にあることを検査する],
//   処理: [1: node_budget と depth_limit が policy の上下限に入ることを確認する],
//   引数: [config: 検査対象の設定], [policy: 上下限を持つ調整方針],
//   戻り値: []
//   エラー: [std::invalid_argument: 上下限の外にある場合]
// }
static void validate_config(const TuningConfig& config, const TuningPolicy& policy) {
    if (config.node_budget < policy.min_node_budget || config.node_budget > policy.max_node_budget)
        throw std::invalid_argument("node budget is outside the policy bounds");
    if (config.depth_limit < policy.min_depth_limit || config.depth_limit > policy.max_depth_limit)
        throw std::invalid_argument("depth limit is outside the policy bounds");
}

// {
//   責務: [update_tuning: リーグの未確定率に応じて詰み証明の予算を決定的に調整する],
//   処理: [
//     1: 方針と集計を検査し、現在の設定が上下限の内にあることを確認する,
//     2: 証明件数が0なら、設定を変えずに返す,
//     3: 未確定率が raise_unknown_rate を超えれば、予算を倍率で増やし上限で止める,
//     4: 未確定率が lower_unknown_rate を下回れば、予算を倍率で減らし下限で止める,
//     5: 予算が変わった場合のみ version を1増やす
//   ],
//   引数: [current: 現在の設定], [stats: リーグ集計], [policy: 調整の閾値と上下限]
//   戻り値: [調整後の TuningConfig]
//   エラー: [std::invalid_argument: 方針・設定・集計のいずれかが矛盾する場合]
// }
TuningConfig update_tuning(const TuningConfig& current, const LeagueStats& stats, const TuningPolicy& policy) {
    validate_policy(policy);
    validate_config(current, policy);
    if (stats.unknown_results > stats.proof_attempts)
        throw std::invalid_argument("unknown results exceed proof attempts");

    if (stats.proof_attempts == 0)
        return current;

    const double unknown_rate = static_cast<double>(stats.unknown_results) / static_cast<double>(stats.proof_attempts);
    std::uint64_t next_budget = current.node_budget;
    if (unknown_rate > policy.raise_unknown_rate) {
        next_budget = current.node_budget * policy.raise_numerator / policy.raise_denominator;
        next_budget = std::min(next_budget, policy.max_node_budget);
    } else if (unknown_rate < policy.lower_unknown_rate) {
        next_budget = current.node_budget * policy.lower_numerator / policy.lower_denominator;
        next_budget = std::max(next_budget, policy.min_node_budget);
    }

    TuningConfig updated = current;
    if (next_budget != current.node_budget) {
        updated.node_budget = next_budget;
        updated.version = current.version + 1;
    }
    return updated;
}

} // namespace kadoka::tsumeru
