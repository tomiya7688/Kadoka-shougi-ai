#include "kadoka/uncertainty/abstention.hpp"

#include <cmath>
#include <stdexcept>

namespace {

/* {
  "責務": "require_unit_interval: 0以上1以下の有限な値であることを検査する",
  "処理": [
    "1: 値が有限であることを検査する",
    "2: 値が0以上1以下であることを検査する"
  ],
  "引数": [
    "value: 検査する値",
    "message: 無効な場合にエラーへ含める説明"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "値が無効なら std::invalid_argument",
  "補足": "NaN は有限でないため拒否される。"
} */
void require_unit_interval(const double value, const char* message) {
    // NaN と無限大は std::isfinite で同時に拒否する。
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(message);
}

} // namespace

namespace kadoka::uncertainty {

/* {
  "責務": "AbstentionThresholds: 棄権閾値と上位閾値を検査して保持する",
  "処理": [
    "1: 両閾値を0以上1以下の有限値として検査する",
    "2: 棄権閾値が上位閾値以下か検査する",
    "3: 両値を保持する"
  ],
  "引数": [
    "abstain_threshold: 棄権閾値",
    "escalate_threshold: 上位閾値"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "閾値が無効、または棄権閾値が上位閾値より大きい場合は std::invalid_argument",
  "補足": "なし"
} */
AbstentionThresholds::AbstentionThresholds(const double abstain_threshold, const double escalate_threshold)
    : abstain_threshold_(abstain_threshold), escalate_threshold_(escalate_threshold) {
    require_unit_interval(abstain_threshold, "abstain_threshold must be finite and within [0, 1]");
    require_unit_interval(escalate_threshold, "escalate_threshold must be finite and within [0, 1]");
    if (abstain_threshold_ > escalate_threshold_)
        throw std::invalid_argument("abstain_threshold must not exceed escalate_threshold");
}

/* {
  "責務": "abstain_threshold: 棄権閾値を返す",
  "処理": "保持している棄権閾値を返す",
  "引数": "なし",
  "戻り値": "棄権閾値",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
double AbstentionThresholds::abstain_threshold() const noexcept {
    return abstain_threshold_;
}

/* {
  "責務": "escalate_threshold: 上位閾値を返す",
  "処理": "保持している上位閾値を返す",
  "引数": "なし",
  "戻り値": "上位閾値",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
double AbstentionThresholds::escalate_threshold() const noexcept {
    return escalate_threshold_;
}

/* {
  "責務": "decide_route: 不確かさと閾値の組から、指す・棄権・上位へ回すの3択を決める",
  "処理": [
    "1: 不確かさが0以上1以下の有限値か検査する",
    "2: 不確かさが棄権閾値未満なら Act を返す",
    "3: 不確かさが上位閾値未満なら Abstain を返す",
    "4: それ以外は Escalate を返す"
  ],
  "引数": [
    "uncertainty: 不確かさ（0以上1以下）",
    "thresholds: 検査済みの閾値の組"
  ],
  "戻り値": "Route",
  "副作用": "なし",
  "エラー": "不確かさが無効なら std::invalid_argument",
  "補足": "境界値は下側の帯に含める。"
} */
Route decide_route(const double uncertainty, const AbstentionThresholds& thresholds) {
    require_unit_interval(uncertainty, "uncertainty must be finite and within [0, 1]");
    if (uncertainty < thresholds.abstain_threshold())
        return Route::Act;
    if (uncertainty < thresholds.escalate_threshold())
        return Route::Abstain;
    return Route::Escalate;
}

} // namespace kadoka::uncertainty
