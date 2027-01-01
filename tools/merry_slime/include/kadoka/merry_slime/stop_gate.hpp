#pragma once

// {
//   責務: [SearchLimits（時間上限）と推論回数・確信度の停止条件を InferenceStopPolicy へ写し、候補ごとの停止判定を提供する],
//   依存: [kadoka_shogi_core（SearchLimits）] [kadoka_shogi_ai_package（InferenceStopPolicy）]
// }

#include "kadoka/ai_package/inference_stop_policy.hpp"
#include "kadoka/engine.hpp"

#include <cstdint>
#include <optional>

namespace kadoka::merry_slime {

// {
//   責務: [StopRuleConfig: 探索の推論回数上限と確信度停止の設定を保持する（時間上限は SearchLimits から受ける）],
//   フィールド: [max_inferences: 評価を試みる候補数の上限（1以上。無効はnullopt）] [confidence: 確信度停止の設定（無効はnullopt）],
//   補足: [推論回数は候補の評価試行数で数える。確信度は呼び出し側が計算して check に渡す]
// }
struct StopRuleConfig {
    std::optional<std::uint64_t> max_inferences{};
    std::optional<shogi::ai_package::ConfidenceStopConfig> confidence{};
};

// {
//   責務: [SearchStopGate: SearchLimitsの時間上限と StopRuleConfig を既存の停止方針に接続し、候補評価の前に停止すべきかを判定する],
//   処理: [
//     1: 時間上限・推論回数上限・確信度停止のどれも無ければ何もしない（常に継続）,
//     2: 有効な条件だけを持つ InferenceStopPolicy を作る（時間は budget=time_limit、負の値は0へ丸める）,
//     3: check呼び出しごとに推論回数と確信度を観測として判定する
//   ],
//   フィールド: [policy_: 有効な停止条件がある時だけ持つ既存の停止方針] [has_time_limit_: 時間上限が指定されたか]
//   補足: [時計は呼び出し側が注入する。Strict では呼び出し側が時間上限を外して渡す]
// }
class SearchStopGate {
  public:
    // {
    //   責務: [SearchStopGate: 探索上限・停止条件・時計を受けて判定器を作る],
    //   引数: [limits: 探索上限（time_limitを使う）] [clock: 単調増加するミリ秒の時計] [rules: 推論回数と確信度の停止条件],
    //   戻り値: [gate: 作った判定器],
    //   エラー: [ai_package::InferenceStopPolicyError: 停止方針の検査に失敗した場合（推論回数上限0・確信度設定の範囲外など）]
    // }
    SearchStopGate(const shogi::SearchLimits& limits, shogi::ai_package::MillisecondClock clock,
                   const StopRuleConfig& rules = {});

    // {
    //   責務: [check: 候補評価を続けてよいかを停止方針で決める],
    //   処理: [1: 有効な停止条件が無ければ継続を返す] [2: 有れば推論回数と確信度を観測として評価する],
    //   引数: [evaluated_candidates: これまでに評価を試みた候補数（推論回数）] [confidence: 今回の確信度（無ければnullopt）],
    //   戻り値: [decision: 停止するか、停止の種別（Time・InferenceCount・Confidence）と理由],
    //   副作用: [停止方針の内部状態（時計の読み取り・確信度の連続回数）を更新する],
    //   エラー: [ai_package::InferenceStopPolicyError: 確信度がNaNまたは0から1の範囲外の場合]
    // }
    [[nodiscard]] shogi::ai_package::StopDecision check(std::uint64_t evaluated_candidates,
                                                        std::optional<double> confidence = std::nullopt);

    // {
    //   責務: [has_time_limit: 時間上限による判定が有効かを返す],
    //   処理: [1: 生成時に時間上限が指定されていたかを返す],
    //   引数: [なし],
    //   戻り値: [enabled: 時間上限が指定されていれば真],
    //   副作用: [なし]
    // }
    [[nodiscard]] bool has_time_limit() const noexcept;

    // {
    //   責務: [has_stop_rule: 有効な停止条件（時間・推論回数・確信度のいずれか）があるかを返す],
    //   処理: [1: 停止方針を作ったかを返す],
    //   引数: [なし],
    //   戻り値: [enabled: 有効な停止条件があれば真],
    //   副作用: [なし]
    // }
    [[nodiscard]] bool has_stop_rule() const noexcept;

  private:
    std::optional<shogi::ai_package::InferenceStopPolicy> policy_;
    bool has_time_limit_ = false;
};

} // namespace kadoka::merry_slime
