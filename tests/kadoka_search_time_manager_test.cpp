#include "kadoka/search_time/time_manager.hpp"

#include <limits>
#include <stdexcept>

/* {
  "責務": {"check": "条件がfalseならテストを失敗させる"},
  "処理": ["条件を確認し、偽なら例外を送出する"],
  "引数": {"condition": "検証条件", "message": "失敗理由"},
  "戻り値": []
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"observation_with": "指定したconfidenceを持つ観測値を作る"},
  "処理": ["既定値の観測値を作り、confidenceだけを置き換える"],
  "引数": {"confidence": "観測値のconfidence"},
  "戻り値": {"observation": "作成した観測値"}
} */
kadoka::search_time::SearchObservation observation_with(const double confidence) {
    kadoka::search_time::SearchObservation observation;
    observation.confidence = confidence;
    return observation;
}

/* {
  "責務": {"main": "予算配分と打ち切り判断の境界を検証する"},
  "処理": [
    "安全余裕を差し引いたhard deadlineを確認する",
    "複雑度に応じたsoft deadlineを確認する",
    "hard deadlineが他の条件より優先されることを確認する",
    "confidenceが閾値に満たない時はsoft deadline後も続行することを確認する",
    "不正入力を拒否することを確認する"
  ],
  "引数": {},
  "戻り値": {"exit_code": "成功時0"}
} */
int main() {
    using namespace kadoka::search_time;

    /* 残り1000ms、安全余裕50ms、複雑度0なら hard=950、soft=950*0.2=190 */
    const TimeBudget easy = begin_time_budget(1000, 0.0);
    check(easy.hard_ms == 950, "hard deadlineが安全余裕を差し引いた値でない");
    check(easy.soft_ms == 190, "複雑度0のsoft deadlineが最小比率でない");

    /* 複雑度1ではsoft deadlineが最大比率になる */
    const TimeBudget hard_position = begin_time_budget(1000, 1.0);
    check(hard_position.soft_ms == 570, "複雑度1のsoft deadlineが最大比率でない");
    check(hard_position.soft_ms <= hard_position.hard_ms, "soft deadlineがhardを超えた");

    /* 探索ごとの上限はhard deadlineを短くする */
    const TimeBudget limited = begin_time_budget(1000, 0.0, 300);
    check(limited.hard_ms == 300, "探索上限が反映されない");
    check(limited.soft_ms == 60, "上限後のsoft deadlineが不正");

    /* 残りが安全余裕以下なら利用可能時間は0 */
    const TimeBudget empty = begin_time_budget(10, 0.5);
    check(empty.hard_ms == 0 && empty.soft_ms == 0, "残り時間不足の予算が0でない");

    /* hard deadlineは、confidenceが高くても優先して止める */
    check(decide_iteration_stop(easy, 950, observation_with(1.0)) == StopDecision::kHardDeadline,
          "hard deadlineで止まらない");

    /* soft deadline以降はconfidenceが閾値以上の時だけ止める */
    check(decide_iteration_stop(easy, 200, observation_with(0.9)) == StopDecision::kSoftConfident,
          "soft deadlineでconfidence停止しない");
    check(decide_iteration_stop(easy, 200, observation_with(0.5)) == StopDecision::kContinue,
          "confidenceが低いのに続行しない");
    /* soft deadline前は、confidenceが高くても続行する */
    check(decide_iteration_stop(easy, 100, observation_with(1.0)) == StopDecision::kContinue,
          "soft deadline前に止まる");

    /* 不正入力の拒否 */
    bool rejected = false;
    try {
        (void)begin_time_budget(-1, 0.5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "負の残り時間が拒否されない");

    rejected = false;
    try {
        (void)decide_iteration_stop(easy, 0, observation_with(std::numeric_limits<double>::quiet_NaN()));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "NaNのconfidenceが拒否されない");

    rejected = false;
    try {
        (void)begin_time_budget(1000, 0.5, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "探索上限0が拒否されない");

    return 0;
}
