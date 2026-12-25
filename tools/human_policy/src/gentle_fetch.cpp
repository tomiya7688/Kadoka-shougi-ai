#include "kadoka/human_policy/gentle_fetch.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::human_policy {
namespace {

/* {
  "責務": { "validate_fetch_policy": "取得規則の値が待機判定に使える範囲かを検査する" },
  "処理": [
    "基本間隔が有限かつ0以上かを検査する",
    "バックオフの初項が有限かつ0より大きいかを検査する",
    "バックオフの上限が有限かつ初項以上かを検査する",
    "ジッターの割合が有限かつ0以上1以下かを検査する",
    "試行回数の上限が1以上かを検査する"
  ],
  "引数": { "policy": "検査する規則" },
  "戻り値": {},
  "副作用": [ "なし" ],
  "エラー": { "std::invalid_argument": "いずれかの条件に違反する場合" }
} */
void validate_fetch_policy(const FetchPolicy& policy) {
    if (!std::isfinite(policy.base_interval_seconds) || policy.base_interval_seconds < 0.0)
        throw std::invalid_argument("base_interval_seconds must be finite and non-negative");
    if (!std::isfinite(policy.backoff_base_seconds) || policy.backoff_base_seconds <= 0.0)
        throw std::invalid_argument("backoff_base_seconds must be finite and positive");
    if (!std::isfinite(policy.backoff_max_seconds) || policy.backoff_max_seconds < policy.backoff_base_seconds)
        throw std::invalid_argument("backoff_max_seconds must be finite and at least backoff_base_seconds");
    if (!std::isfinite(policy.jitter_ratio) || policy.jitter_ratio < 0.0 || policy.jitter_ratio > 1.0)
        throw std::invalid_argument("jitter_ratio must be within [0, 1]");
    if (policy.max_attempts < 1)
        throw std::invalid_argument("max_attempts must be at least 1");
}

} // namespace

/* {
  "責務": { "decide_next_fetch": "HTTP 応答と規則から、次の取得動作と待機秒数を決める" },
  "処理": [
    "規則と jitter_unit、Retry-After を検査する",
    "キルスイッチが入っていれば stop にする",
    "2xx なら proceed とし、基本間隔に jitter を加えた秒数を待つ",
    "429 / 5xx なら試行回数に余裕がある時だけ retry とする。待機は指数バックオフを上限で抑え jitter を加え、Retry-After 以上にする",
    "それ以外の状態は取得元の方針変更の可能性があるため stop にする"
  ],
  "引数": {
    "policy": "待機と再試行の規則",
    "status_code": "HTTP のステータスコード",
    "retry_after_seconds": "応答の Retry-After の秒数（無ければ nullopt）",
    "attempt": "同じリクエストの試行番号（0始まり）",
    "jitter_unit": "[0, 1) の値（乱数は呼び出し側が与える）",
    "kill_switch": "取得を止める指示が入っているならtrue"
  },
  "戻り値": { "decision": "次の動作と待機秒数" },
  "副作用": [ "なし" ],
  "エラー": {
    "std::invalid_argument": "規則の値が範囲外、jitter_unit が [0,1) の外、Retry-After が負または非有限の場合"
  },
  "補足": [
    "通信やスリープは行わない",
    "バックオフの上限を超えないように、ジッターの後で上限を掛ける"
  ]
} */
FetchDecision decide_next_fetch(const FetchPolicy& policy, const int status_code,
                                const std::optional<double> retry_after_seconds, const std::size_t attempt,
                                const double jitter_unit, const bool kill_switch) {
    validate_fetch_policy(policy);
    if (!std::isfinite(jitter_unit) || jitter_unit < 0.0 || jitter_unit >= 1.0)
        throw std::invalid_argument("jitter_unit must be within [0, 1)");
    if (retry_after_seconds && (!std::isfinite(*retry_after_seconds) || *retry_after_seconds < 0.0))
        throw std::invalid_argument("retry_after_seconds must be finite and non-negative");

    // キルスイッチは状態によらず最優先で止める。
    if (kill_switch)
        return {FetchAction::stop, 0.0};

    const double jitter_factor = 1.0 + policy.jitter_ratio * jitter_unit;

    if (status_code >= 200 && status_code < 300)
        return {FetchAction::proceed, policy.base_interval_seconds * jitter_factor};

    if (status_code == 429 || (status_code >= 500 && status_code < 600)) {
        // 試行回数の上限に達していれば、これ以上は試さない。
        if (attempt + 1 >= policy.max_attempts)
            return {FetchAction::stop, 0.0};
        // 2^attempt は大きくなると無限大になるが、min で上限に抑えられる。
        const double exponential = policy.backoff_base_seconds * std::pow(2.0, static_cast<double>(attempt));
        const double backoff = std::min(policy.backoff_max_seconds, exponential * jitter_factor);
        // Retry-After が指定されていれば、それより短く待たない。
        const double wait = std::max(backoff, retry_after_seconds.value_or(0.0));
        return {FetchAction::retry, wait};
    }

    // 401・403・404 などは取得元の方針が変わった可能性があるため、自動では続けない。
    return {FetchAction::stop, 0.0};
}

} // namespace kadoka::human_policy
