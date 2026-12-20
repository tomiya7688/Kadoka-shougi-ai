#include "kadoka/merry_slime/stop_gate.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka;
using merry_slime::SearchStopGate;
using shogi::ai_package::StopKind;

// {
//   責務: [require: 条件が偽なら例外で失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [FakeClock: テストから現在時刻（ミリ秒）を書き換えられる時計を作る],
//   フィールド: [now: 現在時刻（ミリ秒）の共有値]
// }
struct FakeClock {
    std::shared_ptr<std::int64_t> now = std::make_shared<std::int64_t>(0);

    // {
    //   責務: [operator(): 現在の時刻を返す],
    //   戻り値: [time: 現在時刻（ミリ秒）],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::chrono::milliseconds operator()() const {
        return std::chrono::milliseconds{*now};
    }
};

// {
//   責務: [test_no_time_limit: 時間上限が無ければ判定器は作られず、常に継続することを確かめる],
//   処理: [1: 上限なしでgateを作る] [2: 多数の候補数で判定して継続を確かめる]
// }
void test_no_time_limit() {
    FakeClock clock;
    SearchStopGate gate(shogi::SearchLimits{}, clock);
    require(!gate.has_time_limit(), "no time limit should not create a time gate");
    for (std::uint64_t n = 0; n < 1000; ++n)
        require(!gate.check(n).stop, "without a time limit the gate must continue");
}

// {
//   責務: [test_time_budget: 時間上限が時間停止（budget=time_limit）として働くことを確かめる],
//   処理: [1: 10msの上限でgateを作る] [2: 9msでは継続し、10msで時間停止になることを確かめる]
// }
void test_time_budget() {
    FakeClock clock;
    shogi::SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds{10};
    SearchStopGate gate(limits, clock);
    require(gate.has_time_limit(), "time limit should enable the time gate");
    require(!gate.check(0).stop, "gate should continue at 0 ms");
    *clock.now = 9;
    require(!gate.check(1).stop, "gate should continue before the budget");
    *clock.now = 10;
    const auto decision = gate.check(2);
    require(decision.stop, "gate should stop when the budget is reached");
    require(decision.kind == StopKind::Time, "stop kind should be Time");
}

// {
//   責務: [test_negative_budget: 負の時間上限が0へ丸められ、即時停止になることを確かめる],
//   処理: [1: 負の上限でgateを作る] [2: 最初の判定で停止することを確かめる]
// }
void test_negative_budget() {
    FakeClock clock;
    shogi::SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds{-5};
    SearchStopGate gate(limits, clock);
    const auto decision = gate.check(0);
    require(decision.stop && decision.kind == StopKind::Time, "negative budget should stop immediately");
}

} // namespace

// {
//   責務: [main: 停止判定の検査を順に実行し、結果を標準出力と終了コードで返す],
//   戻り値: [終了コード: 全件成功で0、失敗で1]
// }
int main() {
    try {
        test_no_time_limit();
        test_time_budget();
        test_negative_budget();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_stop_gate_test OK\n";
    return 0;
}
