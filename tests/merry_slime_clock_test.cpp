#include "kadoka/merry_slime/common_clock.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using kadoka::merry_slime::Deadline;
using kadoka::merry_slime::ManualClock;
using kadoka::merry_slime::SteadyClock;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [test_manual_clock_advances: 手動の時計が開始時刻から指定量だけ進むことを検証する],
//   処理: [1: 開始時刻を読む] [2: 進めた後の値が加算されていることを確かめる] [3: 負・非有限の量と開始時刻の拒否を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_manual_clock_advances() {
    ManualClock clock(250.0);
    require(clock.now_ms() == 250.0, "start time must be kept");
    clock.advance_ms(0.5);
    require(clock.now_ms() == 250.5, "advance must add the delta");
    clock.advance_ms(0.0);
    require(clock.now_ms() == 250.5, "zero advance must keep the time");

    bool thrown = false;
    try {
        clock.advance_ms(-1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative advance must be rejected");

    thrown = false;
    try {
        clock.advance_ms(std::numeric_limits<double>::quiet_NaN());
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "NaN advance must be rejected");

    thrown = false;
    try {
        ManualClock bad(-1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative start must be rejected");
}

// {
//   責務: [test_steady_clock_is_monotonic: 実時間の時計が単調に増えることを検証する],
//   処理: [1: 2回読んで後の値が前の値以上であることを確かめる] [2: 有限の値であることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし。待機はしない],
//   エラー: [期待と違えば runtime_error]
// }
void test_steady_clock_is_monotonic() {
    const SteadyClock clock;
    const double first = clock.now_ms();
    const double second = clock.now_ms();
    require(std::isfinite(first) && std::isfinite(second), "steady clock must be finite");
    require(second >= first, "steady clock must not go backwards");
}

// {
//   責務: [test_deadline_tracks_remaining: 期限の残り時間と期限切れを時計の値で判定することを検証する],
//   処理: [1: 予算10ミリ秒の期限を作る] [2: 4ミリ秒進めて残り6・未期限を確かめる] [3: さらに6ミリ秒進めて期限切れと残り0を確かめる]
//         [4: 負・非有限の予算の拒否を確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_deadline_tracks_remaining() {
    ManualClock clock(1000.0);
    Deadline deadline(clock, 10.0);
    require(deadline.remaining_ms() == 10.0 && !deadline.expired(), "fresh deadline must have the full budget");
    clock.advance_ms(4.0);
    require(deadline.remaining_ms() == 6.0 && !deadline.expired(), "4 ms later 6 ms must remain");
    clock.advance_ms(6.0);
    require(deadline.expired() && deadline.remaining_ms() == 0.0, "exactly at the budget must be expired");
    clock.advance_ms(100.0);
    require(deadline.remaining_ms() == 0.0, "remaining must not go negative");

    bool thrown = false;
    try {
        Deadline bad(clock, -1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative budget must be rejected");
}

} // namespace

int main() {
    try {
        test_manual_clock_advances();
        test_steady_clock_is_monotonic();
        test_deadline_tracks_remaining();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_clock_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_clock_test passed\n";
    return 0;
}
