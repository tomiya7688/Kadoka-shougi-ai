#undef NDEBUG
#include "kadoka/runtime/time_control_mode.hpp"

#include <cassert>
#include <chrono>
#include <stdexcept>

using namespace std::chrono_literals;
using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

// 例外が送出されるかを調べる
template <typename F> bool throws_invalid_argument(F&& f) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

} // namespace

int main() {
    {
        const PlayerTimeControl a = make_time_control(TimeControlMode::MainTimeOnly, 5000ms);
        assert(a.main_time == 5000ms);
        assert(a.byoyomi == 0ms);
        const PlayerTimeControl b = make_time_control(TimeControlMode::PerMove, 300ms);
        assert(b.main_time == 0ms);
        assert(b.byoyomi == 300ms);
    }

    {
        assert(throws_invalid_argument([] { (void)make_time_control(TimeControlMode::MainTimeOnly, 0ms); }));
        assert(throws_invalid_argument([] { (void)make_time_control(TimeControlMode::PerMove, 0ms); }));
        assert(throws_invalid_argument([] { (void)make_time_control(TimeControlMode::PerMove, -1ms); }));
        assert(throws_invalid_argument([] { (void)make_time_control(TimeControlMode::MainTimeOnly, -5ms); }));
    }

    {
        assert(to_string(TimeControlMode::MainTimeOnly) == "main_time_only");
        assert(to_string(TimeControlMode::PerMove) == "per_move");
        for (const TimeControlMode mode : {TimeControlMode::MainTimeOnly, TimeControlMode::PerMove}) {
            const auto parsed = parse_time_control_mode(to_string(mode));
            assert(parsed.has_value());
            assert(*parsed == mode);
        }
        assert(!parse_time_control_mode("unknown").has_value());
        assert(!parse_time_control_mode("").has_value());
        assert(!parse_time_control_mode("PerMove").has_value());
    }

    {
        // 一手時間制では、手番ごとに予算が満額に戻る
        MatchClock clock{make_time_control(TimeControlMode::PerMove, 100ms), std::nullopt};
        const SearchLimits configured;
        for (int i = 0; i < 3; ++i) {
            clock.begin_turn(Color::Black);
            assert(clock.effective_search_limits(Color::Black, configured).time_limit == 100ms);
            assert(!clock.charge(Color::Black, 90ms).time_forfeit);
        }
    }

    {
        // 持ち手制では、持ち時間を超えると時間切れになる
        MatchClock clock{make_time_control(TimeControlMode::MainTimeOnly, 100ms), std::nullopt};
        clock.begin_turn(Color::Black);
        assert(!clock.charge(Color::Black, 60ms).time_forfeit);
        clock.begin_turn(Color::Black);
        assert(clock.charge(Color::Black, 41ms).time_forfeit);
    }

    return 0;
}
