#include "kadoka/merry_slime/stop_gate.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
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

// {
//   責務: [test_inference_limit: 推論回数上限が評価試行数で停止し、時間上限が無くても働くことを確かめる],
//   処理: [1: 上限3の停止規則でgateを作る] [2: 試行数2では継続し、3で推論回数停止になることを確かめる]
// }
void test_inference_limit() {
    FakeClock clock;
    merry_slime::StopRuleConfig rules;
    rules.max_inferences = 3;
    SearchStopGate gate(shogi::SearchLimits{}, clock, rules);
    require(gate.has_stop_rule() && !gate.has_time_limit(), "inference rule alone should enable only the stop rule");
    require(!gate.check(2).stop, "gate should continue before the inference limit");
    const auto decision = gate.check(3);
    require(decision.stop && decision.kind == StopKind::InferenceCount, "gate should stop at the inference limit");
}

// {
//   責務: [test_confidence_rule: 確信度が閾値以上の連続回数に達すると停止し、欠損で連続が途切れることを確かめる],
//   処理: [1: 閾値0.5・連続2回の規則でgateを作る] [2: 0.6・欠損・0.6の順で1回目の停止が無いことを確かめる] [3: 0.6・0.7で停止することを確かめる]
// }
void test_confidence_rule() {
    FakeClock clock;
    merry_slime::StopRuleConfig rules;
    rules.confidence = shogi::ai_package::ConfidenceStopConfig{0.5, 2};
    SearchStopGate gate(shogi::SearchLimits{}, clock, rules);
    require(!gate.check(0, 0.6).stop, "first high confidence should not stop with two required checks");
    require(!gate.check(1, std::nullopt).stop, "a missing confidence should break the streak");
    require(!gate.check(2, 0.6).stop, "streak should restart after a missing confidence");
    const auto decision = gate.check(3, 0.7);
    require(decision.stop && decision.kind == StopKind::Confidence, "two consecutive high confidences should stop");
}

// {
//   責務: [test_no_rule_keeps_running: 停止条件が何も無ければ判定器を作らず継続することを確かめる],
//   処理: [1: 規則なしのgateを作る] [2: 確信度を渡しても継続することを確かめる]
// }
void test_no_rule_keeps_running() {
    FakeClock clock;
    SearchStopGate gate(shogi::SearchLimits{}, clock, merry_slime::StopRuleConfig{});
    require(!gate.has_stop_rule(), "without rules no policy should be created");
    require(!gate.check(100, 1.0).stop, "without rules the gate must continue");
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
        test_inference_limit();
        test_confidence_rule();
        test_no_rule_keeps_running();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_stop_gate_test OK\n";
    return 0;
}
