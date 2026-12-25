#undef NDEBUG
#include "kadoka/runtime/match_clock.hpp"

#include <cassert>
#include <chrono>
#include <optional>
#include <stdexcept>
#include <type_traits>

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

    // 上限ちょうどは受け付け、上限 + 1 ms は拒否する（仮の値（#545））
    {
        MatchClock clock{
            PlayerTimeControl{kMaxClockInput, kMaxClockInput},
            std::nullopt,
        };
        clock.begin_turn(Color::Black);
        const SearchLimits effective = clock.effective_search_limits(Color::Black, SearchLimits{});
        assert(effective.time_limit == kMaxClockInput * 2);
        assert(clock.snapshot().black_main_remaining == kMaxClockInput);
    }

    {
        bool threw_main = false;
        bool threw_byoyomi = false;
        try {
            (void)MatchClock{PlayerTimeControl{kMaxClockInput + 1ms, 0ms}, std::nullopt};
        } catch (const std::invalid_argument&) {
            threw_main = true;
        }
        try {
            (void)MatchClock{std::nullopt, PlayerTimeControl{0ms, kMaxClockInput + 1ms}};
        } catch (const std::invalid_argument&) {
            threw_byoyomi = true;
        }
        assert(threw_main);
        assert(threw_byoyomi);
    }

    // 0 と 1ns の境界: 残りが 1ns でも、探索上限は 1 ms に切り上げる
    {
        MatchClock clock{
            PlayerTimeControl{1ms, 0ms},
            std::nullopt,
        };
        clock.begin_turn(Color::Black);
        assert(!clock.charge(Color::Black, 999999ns).time_forfeit);
        assert(clock.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 1ms);
        assert(clock.snapshot().black_main_remaining == 0ms);

        assert(!clock.charge(Color::Black, 1ns).time_forfeit);
        assert(clock.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 0ms);
    }

    // ceil 境界: 残り 1000000ns は 1 ms、1000001ns は 2 ms
    {
        MatchClock exact{PlayerTimeControl{2ms, 0ms}, std::nullopt};
        exact.begin_turn(Color::Black);
        assert(!exact.charge(Color::Black, 1000000ns).time_forfeit);
        assert(exact.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 1ms);

        MatchClock over{PlayerTimeControl{2ms, 0ms}, std::nullopt};
        over.begin_turn(Color::Black);
        assert(!over.charge(Color::Black, 999999ns).time_forfeit);
        assert(over.effective_search_limits(Color::Black, SearchLimits{}).time_limit == 2ms);
    }

    // 再試行（同じ手番の再計上）: 400 + 350 + 300 = 1050 ms で、秒読み 1000 ms を超える
    {
        MatchClock clock{PlayerTimeControl{0ms, 1000ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        assert(!clock.charge(Color::Black, 400ms).time_forfeit);
        assert(!clock.charge(Color::Black, 350ms).time_forfeit);
        const ClockChargeResult last = clock.charge(Color::Black, 300ms);
        assert(last.time_forfeit);
        assert(last.elapsed_this_turn == 1050ms);
    }

    // 負の経過時間は 0 として扱う
    {
        MatchClock clock{PlayerTimeControl{100ms, 0ms}, std::nullopt};
        clock.begin_turn(Color::Black);
        const ClockChargeResult negative = clock.charge(Color::Black, -5ns);
        assert(!negative.time_forfeit);
        assert(negative.elapsed_this_turn == 0ns);
        assert(clock.snapshot().black_main_remaining == 100ms);
    }

    // 累積の飽和: 上限を超えても、オーバーフローせず上限で止まる
    {
        const std::chrono::nanoseconds max = std::chrono::nanoseconds::max();
        MatchClock clock{PlayerTimeControl{0ms, kMaxClockInput}, std::nullopt};
        clock.begin_turn(Color::Black);
        const ClockChargeResult first = clock.charge(Color::Black, max);
        assert(first.time_forfeit);
        assert(first.elapsed_this_turn == max);
        const ClockChargeResult second = clock.charge(Color::Black, max);
        assert(second.time_forfeit);
        assert(second.elapsed_this_turn == max);
        assert(clock.snapshot().black_elapsed == max);
    }

    {
        const std::chrono::nanoseconds max = std::chrono::nanoseconds::max();
        MatchClock clock{std::nullopt, std::nullopt};
        clock.begin_turn(Color::White);
        (void)clock.charge(Color::White, max);
        (void)clock.charge(Color::White, max);
        assert(clock.snapshot().white_elapsed == max);
    }

    // noexcept の契約（例外を投げない関数）
    // 関数の型に noexcept が付いていることを確認する（noexcept 式の評価は環境差があるため使わない）
    static_assert(std::is_same_v<decltype(&MatchClock::begin_turn), void (MatchClock::*)(Color) noexcept>);
    static_assert(std::is_same_v<decltype(&MatchClock::charge),
                                 ClockChargeResult (MatchClock::*)(Color, std::chrono::nanoseconds) noexcept>);
    static_assert(std::is_same_v<decltype(&MatchClock::snapshot), MatchClockSnapshot (MatchClock::*)() const noexcept>);

    return 0;
}
