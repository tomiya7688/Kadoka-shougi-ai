#include "kadoka/merry_slime/stop_gate.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace kadoka::merry_slime {

// {
//   責務: [SearchStopGate: 時間上限を時間停止へ写した判定器を作る],
//   処理: [1: time_limitが無ければ判定器を作らない] [2: 負の時間上限は0へ丸め、time.budgetに設定する] [3: 時間停止だけのStopPolicyConfigでInferenceStopPolicyを作る],
//   引数: [limits: 探索上限] [clock: ミリ秒時計],
//   戻り値: [gate: 作った判定器],
//   副作用: [なし],
//   エラー: [InferenceStopPolicyError: 設定の検査に失敗した場合]
// }
SearchStopGate::SearchStopGate(const shogi::SearchLimits& limits, shogi::ai_package::MillisecondClock clock) {
    if (!limits.time_limit.has_value())
        return;
    // 負の上限は即時停止と同じ意味になるため、0 へ丸める（停止方針は負の予算を拒否する）。
    shogi::ai_package::TimeStopConfig time;
    time.budget = std::max(*limits.time_limit, std::chrono::milliseconds{0});
    shogi::ai_package::StopPolicyConfig config;
    config.time = time;
    policy_.emplace(std::move(config), std::move(clock));
}

// {
//   責務: [check: 候補評価を続けてよいかを時間停止の判定で決める],
//   処理: [1: 判定器が無ければ継続を返す] [2: 有れば推論回数0・確信度なしの観測で評価する],
//   引数: [evaluated_candidates: これまでの候補数（時間停止の判定には使わない）],
//   戻り値: [decision: 停止判定],
//   副作用: [停止方針の時計を読む]
// }
shogi::ai_package::StopDecision SearchStopGate::check(std::uint64_t evaluated_candidates) {
    if (!policy_.has_value())
        return shogi::ai_package::StopDecision::continue_decision();
    shogi::ai_package::StopObservation observation;
    observation.inference_count = evaluated_candidates;
    return policy_->evaluate(observation);
}

// {
//   責務: [has_time_limit: 時間上限による判定が有効かを返す],
//   処理: [1: 判定器の有無を返す],
//   引数: [なし],
//   戻り値: [enabled: 判定器があれば真],
//   副作用: [なし]
// }
bool SearchStopGate::has_time_limit() const noexcept {
    return policy_.has_value();
}

} // namespace kadoka::merry_slime
