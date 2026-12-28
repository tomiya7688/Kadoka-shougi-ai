#include "kadoka/merry_slime/common_clock.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::merry_slime {

double SteadyClock::now_ms() const {
    // 1: steady_clock の現在時刻を取る（Issue #443）
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    // 2: ミリ秒の浮動小数へ変換する（Issue #443）
    return std::chrono::duration<double, std::milli>(now).count();
}

ManualClock::ManualClock(double start_ms) {
    // 1: 開始時刻が有限で0以上であることを確かめる（Issue #443）
    if (!std::isfinite(start_ms) || start_ms < 0.0)
        throw std::invalid_argument("manual clock: start_ms must be finite and non-negative");
    // 2: 現在値として保持する（Issue #443）
    now_ = start_ms;
}

double ManualClock::now_ms() const {
    // 1: 保持している現在値を返す（Issue #443）
    return now_;
}

void ManualClock::advance_ms(double delta_ms) {
    // 1: 進める量が有限で0以上であることを確かめる（Issue #443）
    if (!std::isfinite(delta_ms) || delta_ms < 0.0)
        throw std::invalid_argument("manual clock: delta_ms must be finite and non-negative");
    // 2: 現在値に加える（Issue #443）
    now_ += delta_ms;
}

Deadline::Deadline(const Clock& clock, double budget_ms) : clock_(&clock), start_ms_(0.0), budget_ms_(budget_ms) {
    // 1: 予算が有限で0以上であることを確かめる（Issue #443）
    if (!std::isfinite(budget_ms) || budget_ms < 0.0)
        throw std::invalid_argument("deadline: budget_ms must be finite and non-negative");
    // 2: 時計の現在値を開始時刻として保持する（Issue #443）
    start_ms_ = clock.now_ms();
}

double Deadline::remaining_ms() const {
    // 1: 現在値と開始時刻の差を予算から引く（Issue #443）
    const double elapsed = clock_->now_ms() - start_ms_;
    // 2: 負になれば0とする（Issue #443）
    return std::max(0.0, budget_ms_ - elapsed);
}

bool Deadline::expired() const {
    // 1: 残り時間が0なら期限切れとする（Issue #443）
    return remaining_ms() <= 0.0;
}

} // namespace kadoka::merry_slime
