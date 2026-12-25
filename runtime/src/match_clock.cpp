#include "kadoka/runtime/match_clock.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::shogi::runtime {
namespace {

using Nanoseconds = std::chrono::nanoseconds;
using Milliseconds = std::chrono::milliseconds;

/*
{
  "責務": { "nonnegative": "時間の値を 0 以上に丸める" },
  "処理": ["0 より小さい値は 0 にする", "0 以上の値はそのまま返す"],
  "引数": { "value": "丸める前の時間" },
  "戻り値": { "result": "0 以上の時間" }
}
*/
[[nodiscard]] Nanoseconds nonnegative(Nanoseconds value) noexcept {
    return std::max(value, Nanoseconds::zero());
}

/*
{
  "責務": { "saturating_add": "0 以上の 2 つの時間を、上限で止めて加算する" },
  "処理": [
    "b が上限との差より大きければ、上限を返す",
    "そうでなければ a + b を返す"
  ],
  "引数": {
    "a": "0 以上の時間",
    "b": "0 以上の時間"
  },
  "戻り値": { "sum": "a + b。結果が std::chrono::nanoseconds::max() を超える場合は max()" },
  "補足": ["例外を投げない", "負の入力は対象外（呼び出し側で nonnegative を通す）"]
}
*/
[[nodiscard]] Nanoseconds saturating_add(Nanoseconds a, Nanoseconds b) noexcept {
    // 加算前に差を比べて、オーバーフローを起こさない
    if (b > Nanoseconds::max() - a) {
        return Nanoseconds::max();
    }
    return a + b;
}

/*
{
  "責務": { "ceil_milliseconds": "時間を ms に切り上げる" },
  "処理": [
    "0 以下の値は 0 ms にする",
    "正の値は ms 単位に切り上げる（1ns は 1ms、1000000ns は 1ms、1000001ns は 2ms）"
  ],
  "引数": { "value": "切り上げる時間" },
  "戻り値": { "result": "切り上げた ms の値" },
  "補足": ["入力は kMaxClockInput の 2 倍以下のため、切り上げはオーバーフローしない"]
}
*/
[[nodiscard]] Milliseconds ceil_milliseconds(Nanoseconds value) {
    if (value <= Nanoseconds::zero()) {
        return Milliseconds::zero();
    }
    return std::chrono::ceil<Milliseconds>(value);
}

} // namespace

/*
{
  "責務": { "make_side": "1 側の PlayerTimeControl を検査し、時計の状態を作る" },
  "処理": [
    "時計がない側は、そのままの空の状態を返す",
    "持ち時間か秒読みが負なら拒否する",
    "持ち時間か秒読みが kMaxClockInput を超えたら拒否する",
    "検査を通った持ち時間を ns に換算して残り持ち時間にする"
  ],
  "引数": { "control": "この側の持ち時間と秒読み。空なら時計なし" },
  "戻り値": { "state": "この側の時計の初期状態" },
  "エラー": {
    "std::invalid_argument": "持ち時間または秒読みが負、または kMaxClockInput を超える"
  },
  "補足": ["kMaxClockInput 以下の ms は ns に換算してもオーバーフローしない"]
}
*/
MatchClock::SideState MatchClock::make_side(std::optional<PlayerTimeControl> control) {
    SideState state;
    state.control = control;
    if (!control.has_value()) {
        return state;
    }
    if (control->main_time < Milliseconds::zero() || control->byoyomi < Milliseconds::zero()) {
        throw std::invalid_argument("match clock durations must be non-negative");
    }
    // 上限を超える値は、ns 換算や加算でのオーバーフローを避けるために拒否する
    if (control->main_time > kMaxClockInput || control->byoyomi > kMaxClockInput) {
        throw std::invalid_argument("match clock durations must not exceed kMaxClockInput");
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
    // 新しい手番の開始では、秒読みと経過時間だけを 0 に戻す
    state.byoyomi_used_this_turn = Nanoseconds::zero();
    state.elapsed_this_turn = Nanoseconds::zero();
}

/*
{
  "責務": { "effective_search_limits": "残りの公式の時間から、探索の実効的な time_limit を求める" },
  "処理": [
    "時計がない側は configured をそのまま返す",
    "残りの秒読みは、秒読みから今の手番の使用量を引き、0 未満にしない",
    "残りの持ち時間と残りの秒読みを加算し、ms に切り上げる",
    "configured.time_limit があり、それが小さければ、そちらを残す"
  ],
  "引数": {
    "color": "探索する側",
    "configured": "設定された探索上限"
  },
  "戻り値": { "effective": "実効的な探索上限" },
  "補足": [
    "時計の状態は変えない",
    "残りの持ち時間と秒読みは kMaxClockInput の 2 倍以下のため、加算はオーバーフローしない",
    "例外は投げない"
  ]
}
*/
SearchLimits MatchClock::effective_search_limits(Color color, const SearchLimits& configured) const {
    SearchLimits effective = configured;
    const SideState& state = side(color);
    if (!state.control.has_value()) {
        return effective;
    }

    const Nanoseconds byoyomi = std::chrono::duration_cast<Nanoseconds>(state.control->byoyomi);
    const Nanoseconds byoyomi_remaining = nonnegative(byoyomi - state.byoyomi_used_this_turn);
    const Milliseconds clock_budget = ceil_milliseconds(saturating_add(state.main_remaining, byoyomi_remaining));

    if (!effective.time_limit.has_value() || clock_budget < *effective.time_limit) {
        effective.time_limit = clock_budget;
    }
    return effective;
}

/*
{
  "責務": { "charge": "指定側に経過時間を計上し、時間切れかどうかを返す" },
  "処理": [
    "負の経過時間は 0 として扱う",
    "累積時間と今の手番の経過時間を飽和加算する",
    "時計がない側は時間切れにならない",
    "持ち時間を先に消費し、残りを今の手番の秒読み使用量へ飽和加算する",
    "今の手番の秒読み使用量が秒読みを超えたら時間切れにする"
  ],
  "引数": {
    "color": "計上する側",
    "elapsed": "今回計上する経過時間。負なら 0 として扱う"
  },
  "戻り値": {
    "time_forfeit": "今の手番の秒読み使用量が秒読みを超えたら true",
    "elapsed_this_turn": "今の手番の経過時間（飽和加算後）"
  },
  "副作用": { "指定側の時計": "持ち時間、今の手番の秒読み使用量、経過時間を更新する" },
  "補足": [
    "例外を投げない（noexcept）",
    "飽和加算の上限は std::chrono::nanoseconds::max() で、それ以上は積み上がらない",
    "上限に達した後も、秒読み超過の判定は上限の値で行う"
  ]
}
*/
ClockChargeResult MatchClock::charge(Color color, Nanoseconds elapsed) noexcept {
    SideState& state = side(color);
    elapsed = nonnegative(elapsed);
    state.total_elapsed = saturating_add(state.total_elapsed, elapsed);
    state.elapsed_this_turn = saturating_add(state.elapsed_this_turn, elapsed);

    if (!state.control.has_value()) {
        return ClockChargeResult{false, state.elapsed_this_turn};
    }

    // 持ち時間を先に消費し、残りを秒読みに回す
    const Nanoseconds from_main = std::min(state.main_remaining, elapsed);
    state.main_remaining -= from_main;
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
