#include "kadoka/search_time_manager/search_time_manager.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::search_time_manager {

namespace {

/* {
  "責務": "[validate_config: 設定の値が使える範囲にあるかを検証する]",
  "処理": "[1: 安全余裕が負でないか調べる] [2: 残りの手数・倍率・係数が有限で範囲内か調べる] [3: 閾値が 0 から 1 の範囲か調べる]",
  "引数": "[config: 検証する設定]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外の値があれば std::invalid_argument]"
} */
void validate_config(const TimeManagerConfig& config) {
    if (config.safety_margin_ms < 0)
        throw std::invalid_argument("safety_margin_ms must be 0 or more");
    if (!std::isfinite(config.expected_moves_left) || config.expected_moves_left < 1.0)
        throw std::invalid_argument("expected_moves_left must be a finite value of 1 or more");
    if (!std::isfinite(config.hard_multiplier) || config.hard_multiplier < 1.0)
        throw std::invalid_argument("hard_multiplier must be a finite value of 1 or more");
    if (!std::isfinite(config.complexity_gain) || config.complexity_gain < 0.0)
        throw std::invalid_argument("complexity_gain must be a finite value of 0 or more");
    if (!std::isfinite(config.soft_confidence_threshold) || config.soft_confidence_threshold < 0.0 ||
        config.soft_confidence_threshold > 1.0)
        throw std::invalid_argument("soft_confidence_threshold must be within [0, 1]");
}

/* {
  "責務": "[is_unit_interval: 値が有限で 0 から 1 の範囲にあるかを判定する]",
  "処理": "[1: 有限かを調べる] [2: 0 以上 1 以下かを調べる]",
  "引数": "[value: 判定する値]",
  "戻り値": "[ok: 範囲内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

TimeBudget begin(const std::int64_t remaining_ms, const double complexity, const TimeManagerConfig& config) {
    if (remaining_ms < 0)
        throw std::invalid_argument("remaining_ms must be 0 or more");
    if (!is_unit_interval(complexity))
        throw std::invalid_argument("complexity must be within [0, 1]");
    validate_config(config);

    // 安全余裕を引いた、実際に使ってよい時間。
    const std::int64_t usable_ms = std::max<std::int64_t>(0, remaining_ms - config.safety_margin_ms);
    const double usable = static_cast<double>(usable_ms);

    // 残りの手数で割った基準の時間。
    const double base = usable / config.expected_moves_left;

    // 複雑度が高いほど soft を伸ばす。hard は使える時間と基準の倍率の小さい方。
    const double soft_raw = base * (1.0 + config.complexity_gain * complexity);
    const double hard_raw = std::min(usable, base * config.hard_multiplier);

    TimeBudget budget;
    budget.hard_ms = static_cast<std::int64_t>(std::floor(hard_raw));
    budget.soft_ms = std::min(static_cast<std::int64_t>(std::floor(soft_raw)), budget.hard_ms);
    return budget;
}

TimeDecision should_continue(const TimeBudget& budget, const std::int64_t elapsed_ms, const double confidence,
                             const TimeManagerConfig& config) {
    if (elapsed_ms < 0)
        throw std::invalid_argument("elapsed_ms must be 0 or more");
    if (!is_unit_interval(confidence))
        throw std::invalid_argument("confidence must be within [0, 1]");
    if (budget.soft_ms < 0 || budget.hard_ms < 0 || budget.soft_ms > budget.hard_ms)
        throw std::invalid_argument("budget must satisfy 0 <= soft_ms <= hard_ms");
    validate_config(config);

    // hard 境界は信頼度に関係なく最優先で止める。
    if (elapsed_ms >= budget.hard_ms)
        return TimeDecision::StopHardDeadline;

    // soft を過ぎた後は、信頼度が閾値以上なら終了し、低ければ hard まで追加する。
    if (elapsed_ms >= budget.soft_ms && confidence >= config.soft_confidence_threshold)
        return TimeDecision::StopSoftConfident;

    return TimeDecision::Continue;
}

} // namespace kadoka::search_time_manager
