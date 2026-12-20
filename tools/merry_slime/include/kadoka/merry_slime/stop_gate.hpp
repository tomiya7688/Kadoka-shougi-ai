#pragma once

// {
//   責務: [SearchLimits（時間上限）をai_package::InferenceStopPolicyの時間停止へ写し、候補ごとの停止判定を提供する],
//   依存: [kadoka_shogi_core（SearchLimits）] [kadoka_shogi_ai_package（InferenceStopPolicy）]
// }

#include "kadoka/ai_package/inference_stop_policy.hpp"
#include "kadoka/engine.hpp"

#include <cstdint>
#include <optional>

namespace kadoka::merry_slime {

// {
//   責務: [SearchStopGate: SearchLimitsの時間上限を既存の停止方針に接続し、候補評価の前に停止すべきかを判定する],
//   処理: [1: time_limitが無ければ何もしない（常に継続）] [2: time_limitがあれば時間停止（budget=time_limit、負の値は0へ丸める）だけを有効にしたInferenceStopPolicyを作る] [3: check呼び出しごとに判定し、時間停止の結論を返す],
//   フィールド: [policy_: 時間上限があるときだけ持つ既存の停止方針]
//   補足: [推論回数・確信度の停止は未接続（確信度 confidence は #16 後続段階）。時計は呼び出し側が注入する]
// }
class SearchStopGate {
  public:
    // {
    //   責務: [SearchStopGate: 探索上限と時計を受けて判定器を作る],
    //   引数: [limits: 探索上限（time_limitだけを使う。Strictでは呼び出し側が時間上限を外して渡す）] [clock: 単調増加するミリ秒の時計],
    //   戻り値: [gate: 作った判定器],
    //   エラー: [ai_package::InferenceStopPolicyError: 停止方針の検査に失敗した場合（通常は起きない）]
    // }
    SearchStopGate(const shogi::SearchLimits& limits, shogi::ai_package::MillisecondClock clock);

    // {
    //   責務: [check: 候補評価を続けてよいかを判定する],
    //   処理: [1: 時間上限が無ければ継続を返す] [2: 時間上限があれば停止方針で時間停止を評価する],
    //   引数: [evaluated_candidates: これまでに評価を試みた候補数（推論回数に相当。現状は判定に使わない）],
    //   戻り値: [decision: 停止するか、停止の種別（Time）と理由],
    //   副作用: [停止方針の内部状態（時計の読み取り）を更新する]
    // }
    [[nodiscard]] shogi::ai_package::StopDecision check(std::uint64_t evaluated_candidates);

    // {
    //   責務: [has_time_limit: 時間上限による判定が有効かを返す],
    //   戻り値: [enabled: 時間上限が有効なら真]
    // }
    [[nodiscard]] bool has_time_limit() const noexcept;

  private:
    std::optional<shogi::ai_package::InferenceStopPolicy> policy_;
};

} // namespace kadoka::merry_slime
