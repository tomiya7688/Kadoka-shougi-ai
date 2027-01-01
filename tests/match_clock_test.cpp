#undef NDEBUG
#include "kadoka/runtime/match_clock.hpp"

#include <cassert>
#include <chrono>
#include <stdexcept>

using namespace std::chrono_literals;
using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

int main() {
    {
        MatchClock clock{
            PlayerTimeControl{1000ms, 200ms},
            std::nullopt,
        };
        clock.begin_turn(Color::Black);

        SearchLimits configured;
        const SearchLimits first = clock.effective_search_limits(Color::Black, configured);
        assert(first.time_limit == 1200ms);

        const ClockChargeResult a = clock.charge(Color::Black, 700ms);
        assert(!a.time_forfeit);
        assert(a.elapsed_this_turn == 700ms);
        assert(clock.snapshot().black_main_remaining == 300ms);

        const SearchLimits second = clock.effective_search_limits(Color::Black, configured);
        assert(second.time_limit == 500ms);

        const ClockChargeResult b = clock.charge(Color::Black, 400ms);
        assert(!b.time_forfeit);
        assert(b.elapsed_this_turn == 1100ms);
        assert(clock.snapshot().black_main_remaining == 0ms);

        const SearchLimits third = clock.effective_search_limits(Color::Black, configured);
        assert(third.time_limit == 100ms);

        const ClockChargeResult c = clock.charge(Color::Black, 101ms);
        assert(c.time_forfeit);
        assert(c.elapsed_this_turn == 1201ms);
    }

    {
        MatchClock clock{
            PlayerTimeControl{0ms, 100ms},
            std::nullopt,
        };

        clock.begin_turn(Color::Black);
        assert(!clock.charge(Color::Black, 60ms).time_forfeit);

        // Byoyomi resets only when the next turn for that side begins.
        clock.begin_turn(Color::Black);
        assert(!clock.charge(Color::Black, 60ms).time_forfeit);
        assert(clock.snapshot().black_main_remaining == 0ms);
        assert(clock.snapshot().black_elapsed == 120ms);
    }

    {
        MatchClock clock{
            PlayerTimeControl{500ms, 100ms},
            std::nullopt,
        };
        clock.begin_turn(Color::Black);

        SearchLimits configured;
        configured.time_limit = 50ms;
        const SearchLimits effective = clock.effective_search_limits(Color::Black, configured);
        assert(effective.time_limit == 50ms);
    }

    {
        MatchClock clock{std::nullopt, std::nullopt};
        clock.begin_turn(Color::Black);

        SearchLimits configured;
        configured.time_limit = 25ms;
        const SearchLimits effective = clock.effective_search_limits(Color::Black, configured);
        assert(effective.time_limit == 25ms);

        assert(!clock.charge(Color::Black, 10ms).time_forfeit);
        const MatchClockSnapshot snapshot = clock.snapshot();
        assert(!snapshot.black_main_remaining.has_value());
        assert(snapshot.black_elapsed == 10ms);
    }

    {
        bool threw = false;
        try {
            (void)MatchClock{
                PlayerTimeControl{-1ms, 0ms},
                std::nullopt,
            };
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
    }

    // 以下は #545 の境界値検査。ASan/UBSan 付きでも実行する。
    {
        // 上限ちょうどの持ち時間は受け付け、探索の上限もその値に一致する。
        MatchClock clock{PlayerTimeControl{kMaxMatchClockDuration, 0ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        const SearchLimits effective = clock.effective_search_limits(Color::Black, SearchLimits{});
        assert(effective.time_limit == kMaxMatchClockDuration);
        assert(clock.snapshot().black_main_remaining == kMaxMatchClockDuration);
    }

    {
        // 上限と +1ms の境界。持ち時間と秒読みのどちらでも同じ規則を使う。
        const auto construction_throws = [](PlayerTimeControl control) {
            try {
                (void)MatchClock{control, std::nullopt};
            } catch (const std::invalid_argument&) {
                return true;
            }
            return false;
        };
        assert(!construction_throws(PlayerTimeControl{0ms, 0ms}));
        assert(!construction_throws(PlayerTimeControl{kMaxMatchClockDuration, 0ms}));
        assert(!construction_throws(PlayerTimeControl{0ms, kMaxMatchClockDuration}));
        assert(!construction_throws(PlayerTimeControl{kMaxMatchClockDuration, kMaxMatchClockDuration}));
        assert(construction_throws(PlayerTimeControl{kMaxMatchClockDuration + 1ms, 0ms}));
        assert(construction_throws(PlayerTimeControl{0ms, kMaxMatchClockDuration + 1ms}));
        assert(construction_throws(PlayerTimeControl{-1ms, 0ms}));
        assert(construction_throws(PlayerTimeControl{0ms, -1ms}));
    }

    {
        // 持ち時間と秒読みの合計が int64 ナノ秒を超えても、探索の上限は上限値で止まる。
        MatchClock clock{
            PlayerTimeControl{kMaxMatchClockDuration, kMaxMatchClockDuration},
            std::nullopt,
        };
        clock.begin_turn(Color::Black);
        const SearchLimits effective = clock.effective_search_limits(Color::Black, SearchLimits{});
        assert(effective.time_limit == kMaxMatchClockDuration);
    }

    {
        // 0 の時間制御: 探索の上限は 0 ms、0 ns は時間内、1ns で時間切れ。
        MatchClock clock{PlayerTimeControl{0ms, 0ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        assert(clock.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 0ms);
        assert(!clock.charge(Color::Black, 0ns).time_forfeit);
        assert(clock.charge(Color::Black, 1ns).time_forfeit);
    }

    {
        // 1ns の境界。持ち時間ちょうどの消費は時間内、その1ns後で時間切れ。
        MatchClock clock{PlayerTimeControl{1ms, 0ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        assert(clock.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 1ms);

        // 残り 1ns: スナップショットは切り捨てで 0 ms、探索の上限は切り上げで 1 ms。
        assert(!clock.charge(Color::Black, 999999ns).time_forfeit);
        assert(clock.snapshot().black_main_remaining == 0ms);
        assert(clock.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 1ms);

        // 持ち時間ちょうどの消費は時間内。
        assert(!clock.charge(Color::Black, 1ns).time_forfeit);
        // 秒読みが 0 のときの 1ns の超過は時間切れ。
        assert(clock.charge(Color::Black, 1ns).time_forfeit);
    }

    {
        // 切り上げの境界。残り 1000001ns は 2 ms、残り 1000000ns ちょうどは 1 ms。
        MatchClock clock{PlayerTimeControl{2ms, 0ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        assert(!clock.charge(Color::Black, 999999ns).time_forfeit);
        assert(clock.snapshot().black_main_remaining == 1ms);
        assert(clock.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 2ms);

        MatchClock exact{PlayerTimeControl{2ms, 0ms}, std::nullopt};
        exact.begin_turn(Color::Black);
        assert(!exact.charge(Color::Black, 1ms).time_forfeit);
        assert(exact.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 1ms);
    }

    {
        // 負の消費時間は 0 として扱い、残り時間と累積を変えない。
        MatchClock clock{PlayerTimeControl{10ms, 0ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        const ClockChargeResult result = clock.charge(Color::Black, -5ms);
        assert(!result.time_forfeit);
        assert(result.elapsed_this_turn == 0ns);
        assert(clock.snapshot().black_main_remaining == 10ms);
        assert(clock.snapshot().black_elapsed == 0ns);
    }

    {
        // 再試行の計上。不正な出力の間は begin_turn が呼ばれないので、消費は引き継がれる。
        MatchClock clock{PlayerTimeControl{0ms, 1000ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        assert(!clock.charge(Color::Black, 400ms).time_forfeit);
        assert(!clock.charge(Color::Black, 350ms).time_forfeit);
        assert(clock.charge(Color::Black, 300ms).time_forfeit);
    }

    {
        // 累積の飽和。持ち時間の上限を超える消費でも、オーバーフローせず上限で止まる。
        MatchClock clock{PlayerTimeControl{kMaxMatchClockDuration, 0ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        const ClockChargeResult first = clock.charge(Color::Black, std::chrono::nanoseconds::max());
        assert(first.time_forfeit);
        assert(first.elapsed_this_turn == std::chrono::nanoseconds::max());
        const ClockChargeResult second = clock.charge(Color::Black, std::chrono::nanoseconds::max());
        assert(second.time_forfeit);
        assert(second.elapsed_this_turn == std::chrono::nanoseconds::max());
        assert(clock.snapshot().black_elapsed == std::chrono::nanoseconds::max());
    }

    {
        // 秒読みの累積も飽和する。最大の消費を2回しても、時間切れの判定は保たれる。
        MatchClock clock{PlayerTimeControl{0ms, kMaxMatchClockDuration}, std::nullopt};
        clock.begin_turn(Color::Black);
        assert(clock.charge(Color::Black, std::chrono::nanoseconds::max()).time_forfeit);
        assert(clock.charge(Color::Black, std::chrono::nanoseconds::max()).time_forfeit);
        assert(clock.snapshot().black_elapsed == std::chrono::nanoseconds::max());
    }

    return 0;
}
