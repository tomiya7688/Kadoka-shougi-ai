#include "kadoka/merry_slime/stop_gate.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace kadoka::merry_slime {

// {
//   責務: [SearchStopGate: 探索上限と停止条件から、既存の停止方針を作る],
//   処理: [1: time_limitがあれば時間停止（負の値は0へ丸め）を設定する] [2: max_inferencesがあれば推論回数停止を設定する] [3: confidenceがあれば確信度停止を設定する] [4: 有効な条件が1つも無ければ判定器を作らない],
//   引数: [limits: 探索上限] [clock: ミリ秒時計] [rules: 推論回数と確信度の停止条件],
//   戻り値: [gate: 作った判定器],
//   副作用: [なし],
//   エラー: [InferenceStopPolicyError: 設定の検査に失敗した場合]
// }
SearchStopGate::SearchStopGate(const shogi::SearchLimits& limits, shogi::ai_package::MillisecondClock clock,
                               const StopRuleConfig& rules) {
    shogi::ai_package::StopPolicyConfig config;
    if (limits.time_limit.has_value()) {
        has_time_limit_ = true;
        // 負の上限は即時停止と同じ意味になるため、0 へ丸める（停止方針は負の予算を拒否する）。
        shogi::ai_package::TimeStopConfig time;
        time.budget = std::max(*limits.time_limit, std::chrono::milliseconds{0});
        config.time = time;
    }
    if (rules.max_inferences.has_value())
        config.inference = shogi::ai_package::InferenceCountStopConfig{*rules.max_inferences};
    if (rules.confidence.has_value())
        config.confidence = *rules.confidence;
    if (!config.time && !config.inference && !config.confidence)
        return;
    policy_.emplace(std::move(config), std::move(clock));
}

// {
//   責務: [check: 候補評価を続けてよいかを停止方針で決める],
//   処理: [1: 判定器が無ければ継続を返す] [2: 有れば推論回数と確信度を観測にして評価する],
//   引数: [evaluated_candidates: これまでに評価を試みた候補数（推論回数）] [confidence: 今回の確信度（無ければnullopt）],
//   戻り値: [decision: 停止判定],
//   副作用: [停止方針の時計と確信度の連続回数を更新する]
// }
shogi::ai_package::StopDecision SearchStopGate::check(const std::uint64_t evaluated_candidates,
                                                      const std::optional<double> confidence) {
    if (!policy_.has_value())
        return shogi::ai_package::StopDecision::continue_decision();
    shogi::ai_package::StopObservation observation;
    observation.inference_count = evaluated_candidates;
    observation.confidence = confidence;
    return policy_->evaluate(observation);
}

// {
//   責務: [has_time_limit: 時間上限による判定が有効かを返す],
//   処理: [1: 生成時の時間上限の有無を返す],
//   引数: [なし],
//   戻り値: [enabled: 時間上限があれば真],
//   副作用: [なし]
// }
bool SearchStopGate::has_time_limit() const noexcept {
    return has_time_limit_;
}

// {
//   責務: [has_stop_rule: 有効な停止条件があるかを返す],
//   処理: [1: 停止方針の有無を返す],
//   引数: [なし],
//   戻り値: [enabled: 停止方針があれば真],
//   副作用: [なし]
// }
bool SearchStopGate::has_stop_rule() const noexcept {
    return policy_.has_value();
}

} // namespace kadoka::merry_slime
