#include "kadoka/runtime/match_clock.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::shogi::runtime {
namespace {

using Nanoseconds = std::chrono::nanoseconds;
using Milliseconds = std::chrono::milliseconds;

/*
{
  "責務": { "nonnegative": "負の時間を 0 に丸める" },
  "引数": { "value": "判定する時間（ナノ秒）" },
  "戻り値": { "result": "0 以上の時間" }
}
*/
[[nodiscard]] Nanoseconds nonnegative(Nanoseconds value) noexcept {
    return std::max(value, Nanoseconds::zero());
}

/*
{
  "責務": { "saturating_add": "非負の2つの時間を、int64 の上限で止めて加算する" },
  "処理": [
    "lhs の残りの余裕を求める",
    "rhs が余裕を超えるなら上限を返す",
    "超えなければ通常の加算を返す"
  ],
  "引数": {
    "lhs": "加算する左辺（0 以上）",
    "rhs": "加算する右辺（0 以上）"
  },
  "戻り値": { "result": "上限で止めた和" },
  "補足": [
    "累積の消費時間と残り時間の合計で、符号付きオーバーフローを起こさないために使う（#545）"
  ]
}
*/
[[nodiscard]] Nanoseconds saturating_add(Nanoseconds lhs, Nanoseconds rhs) noexcept {
    // 上限までの余裕を先に計算し、加算でオーバーフローさせない
    if (rhs > Nanoseconds::max() - lhs) {
        return Nanoseconds::max();
    }
    return lhs + rhs;
}

/*
{
  "責務": { "ceil_milliseconds": "残り時間を、探索の上限に使えるミリ秒へ切り上げる" },
  "処理": [
    "0 以下なら 0 ms を返す",
    "ミリ秒へ切り上げる",
    "kMaxMatchClockDuration で上限を掛ける"
  ],
  "引数": { "value": "残り時間（ナノ秒）" },
  "戻り値": { "result": "切り上げと上限を適用したミリ秒" },
  "補足": [
    "切り上げは残り時間を超える側に働く。時間切れの最終判定は charge が行う（#545）"
  ]
}
*/
[[nodiscard]] Milliseconds ceil_milliseconds(Nanoseconds value) noexcept {
    if (value <= Nanoseconds::zero()) {
        return Milliseconds::zero();
    }
    // 上限を超える切り上げ結果を kMaxMatchClockDuration で止める
    return std::min(std::chrono::ceil<Milliseconds>(value), kMaxMatchClockDuration);
}

} // namespace

MatchClock::SideState MatchClock::make_side(std::optional<PlayerTimeControl> control) {
    SideState state;
    state.control = control;
    if (!control.has_value()) {
        return state;
    }
    if (control->main_time < Milliseconds::zero() || control->byoyomi < Milliseconds::zero()) {
        throw std::invalid_argument("match clock durations must be non-negative");
    }
    // ナノ秒への変換前に上限を検査し、乗算のオーバーフローを防ぐ（#545）
    if (control->main_time > kMaxMatchClockDuration || control->byoyomi > kMaxMatchClockDuration) {
        throw std::invalid_argument("match clock durations must not exceed kMaxMatchClockDuration");
    }
    state.main_remaining = std::chrono::duration_cast<Nanoseconds>(control->main_time);
    return state;
}

MatchClock::MatchClock(std::optional<PlayerTimeControl> black, std::optional<PlayerTimeControl> white)
    : black_(make_side(black)), white_(make_side(white)) {}

MatchClock::SideState& MatchClock::side(Color color) noexcept {
    return color == Color::Black ? black_ : white_;
}

const MatchClock::SideState& MatchClock::side(Color color) const noexcept {
    return color == Color::Black ? black_ : white_;
}

void MatchClock::begin_turn(Color color) noexcept {
    SideState& state = side(color);
    state.byoyomi_used_this_turn = Nanoseconds::zero();
    state.elapsed_this_turn = Nanoseconds::zero();
}

SearchLimits MatchClock::effective_search_limits(Color color, const SearchLimits& configured) const noexcept {
    SearchLimits effective = configured;
    const SideState& state = side(color);
    if (!state.control.has_value()) {
        return effective;
    }

    const Nanoseconds byoyomi = std::chrono::duration_cast<Nanoseconds>(state.control->byoyomi);
    const Nanoseconds byoyomi_remaining = nonnegative(byoyomi - state.byoyomi_used_this_turn);
    // 残り持ち時間と残り秒読みの合計は飽和加算で求める（#545）
    const Milliseconds clock_budget = ceil_milliseconds(saturating_add(state.main_remaining, byoyomi_remaining));

    if (!effective.time_limit.has_value() || clock_budget < *effective.time_limit) {
        effective.time_limit = clock_budget;
    }
    return effective;
}

ClockChargeResult MatchClock::charge(Color color, Nanoseconds elapsed) noexcept {
    SideState& state = side(color);
    elapsed = nonnegative(elapsed);
    // 累積値は上限で止めて、長時間の計上でもオーバーフローさせない（#545）
    state.total_elapsed = saturating_add(state.total_elapsed, elapsed);
    state.elapsed_this_turn = saturating_add(state.elapsed_this_turn, elapsed);

    if (!state.control.has_value()) {
        return ClockChargeResult{false, state.elapsed_this_turn};
    }

    const Nanoseconds from_main = std::min(state.main_remaining, elapsed);
    state.main_remaining -= from_main;
    // 持ち時間を超えた分は秒読みへ回す。差は非負なので減算はオーバーフローしない
    const Nanoseconds overflow = elapsed - from_main;
    state.byoyomi_used_this_turn = saturating_add(state.byoyomi_used_this_turn, overflow);

    const Nanoseconds byoyomi = std::chrono::duration_cast<Nanoseconds>(state.control->byoyomi);
    return ClockChargeResult{
        state.byoyomi_used_this_turn > byoyomi,
        state.elapsed_this_turn,
    };
}

MatchClockSnapshot MatchClock::snapshot() const noexcept {
    MatchClockSnapshot result;
    if (black_.control.has_value()) {
        result.black_main_remaining = std::chrono::duration_cast<Milliseconds>(black_.main_remaining);
    }
    if (white_.control.has_value()) {
        result.white_main_remaining = std::chrono::duration_cast<Milliseconds>(white_.main_remaining);
    }
    result.black_elapsed = black_.total_elapsed;
    result.white_elapsed = white_.total_elapsed;
    return result;
}

} // namespace kadoka::shogi::runtime
