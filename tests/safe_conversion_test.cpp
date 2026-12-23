#include "kadoka/safe_conversion/safe_conversion.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::safe_conversion::Config;
using kadoka::safe_conversion::ConversionStateMachine;
using kadoka::safe_conversion::deterministic_profile;
using kadoka::safe_conversion::FallbackReason;
using kadoka::safe_conversion::Mode;
using kadoka::safe_conversion::Observation;
using kadoka::safe_conversion::RegretThresholdDetector;
using kadoka::safe_conversion::Telemetry;
using kadoka::safe_conversion::TransitionReason;

/* { "責務": "require: 失敗時に理由を報告する回帰条件", "処理": [ "条件が偽なら例外を送出する" ], "引数": { "condition": "期待条件", "message": "失敗理由" }, "戻り値": "なし", "副作用": "なし", "エラー": "条件が偽なら runtime_error" } */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* { "責務": "make_machine: テスト用の閾値で状態機械を作る（確認3手・静穏2手・後悔閾値0.3）", "処理": [ "固定の Config と閾値 0.3 の検出器で作る" ], "引数": {}, "戻り値": "状態機械", "副作用": "なし", "エラー": "なし" } */
ConversionStateMachine make_machine() {
    Config config;
    config.risk_limit = 0.1;
    config.min_safety_margin = 0.5;
    config.min_conversion_confidence = 0.7;
    config.confirm_plies = 3;
    config.release_plies = 2;
    return ConversionStateMachine(config, std::make_unique<RegretThresholdDetector>(0.3));
}

/* { "責務": "calm: 危険が低く、ミスも勝ち筋も無い観測を作る", "処理": [ "既定の安全な値を入れる" ], "引数": {}, "戻り値": "観測", "副作用": "なし", "エラー": "なし" } */
Observation calm() {
    Observation observation;
    observation.catastrophic_risk = 0.0;
    observation.safety_margin = 0.6;
    observation.opponent_regret = 0.0;
    observation.conversion_confidence = 0.0;
    observation.winning_route_established = false;
    return observation;
}

/* { "責務": "mistake: 相手のミスがあり、勝ち筋は未確定の観測を作る", "処理": [ "calm に後悔 1.0 を加える" ], "引数": {}, "戻り値": "観測", "副作用": "なし", "エラー": "なし" } */
Observation mistake() {
    Observation observation = calm();
    observation.opponent_regret = 1.0;
    return observation;
}

/* { "責務": "conversion: ミス後に安全な勝ち筋が確立した観測を作る", "処理": [ "mistake に安全マージン・信頼度・勝ち筋を加える" ], "引数": {}, "戻り値": "観測", "副作用": "なし", "エラー": "なし" } */
Observation conversion() {
    Observation observation = mistake();
    observation.safety_margin = 0.9;
    observation.conversion_confidence = 0.9;
    observation.winning_route_established = true;
    return observation;
}

/* { "責務": "test_profile_and_validation: 既定の設定が有効で、不正な設定を拒否することを検証する", "処理": [ "既定の設定を検証する", "範囲外と確認回数0を拒否する" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_profile_and_validation() {
    kadoka::safe_conversion::validate_config(deterministic_profile());

    Config bad = deterministic_profile();
    bad.risk_limit = 1.5;
    bool rejected = false;
    try {
        kadoka::safe_conversion::validate_config(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "risk_limit above 1 must be rejected");

    bad = deterministic_profile();
    bad.confirm_plies = 0;
    rejected = false;
    try {
        kadoka::safe_conversion::validate_config(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "confirm_plies 0 must be rejected");
}

/* { "責務": "test_detector: 後悔の閾値の境界と不正な閾値を検証する", "処理": [ "閾値ちょうどをミスとみなす", "負の閾値を拒否する" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_detector() {
    const RegretThresholdDetector detector(0.3);
    Observation observation = calm();
    observation.opponent_regret = 0.3;
    require(detector.is_mistake(observation), "regret equal to the threshold must be a mistake");
    observation.opponent_regret = 0.29;
    require(!detector.is_mistake(observation), "regret below the threshold must not be a mistake");

    bool rejected = false;
    try {
        const RegretThresholdDetector bad(-0.1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative threshold must be rejected");
}

/* { "責務": "test_hysteresis_and_conversion: 単発のミスでは遷移せず、確認回数の連続でPressure、さらに転換条件の連続でConvertへ進むことを検証する", "処理": [ "単発ミスで Survive のままを確かめる", "3手連続で Pressure を確かめる", "3手連続で Convert を確かめる" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_hysteresis_and_conversion() {
    ConversionStateMachine machine = make_machine();
    Telemetry t = machine.update(mistake());
    require(t.mode == Mode::Survive, "a single mistake must not enter pressure");
    require(t.fallback == FallbackReason::InsufficientConfirmation, "unconfirmed mistake must report fallback");
    require(t.mistake_detected, "mistake must be recorded in telemetry");

    machine.update(calm());
    require(machine.mode() == Mode::Survive, "noise must not carry the streak across quiet plies");

    machine.update(mistake());
    machine.update(mistake());
    t = machine.update(mistake());
    require(t.mode == Mode::Pressure, "3 consecutive mistakes must enter pressure");
    require(t.previous_mode == Mode::Survive, "previous mode must be recorded");
    require(t.reason == TransitionReason::MistakeConfirmed, "reason must be mistake_confirmed");

    t = machine.update(conversion());
    require(t.mode == Mode::Pressure, "one conversion ply must not enter convert");
    t = machine.update(conversion());
    require(t.mode == Mode::Pressure, "two conversion plies must not enter convert");
    t = machine.update(conversion());
    require(t.mode == Mode::Convert, "3 consecutive conversion plies must enter convert");
    require(t.reason == TransitionReason::ConversionConfirmed, "reason must be conversion_confirmed");
    require(t.fallback == FallbackReason::None, "convert must not report fallback");
}

/* { "責務": "test_convert_loss_and_rollback: 転換条件の喪失と危険の上限超過で安全側へ戻ることを検証する", "処理": [ "Convert から条件喪失で Pressure へ戻す", "Convert から危険超過で Survive へ戻す" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_convert_loss_and_rollback() {
    ConversionStateMachine machine = make_machine();
    for (int i = 0; i < 3; ++i)
        machine.update(mistake());
    for (int i = 0; i < 3; ++i)
        machine.update(conversion());
    require(machine.mode() == Mode::Convert, "setup must reach convert");

    Telemetry t = machine.update(mistake());
    require(t.mode == Mode::Pressure, "lost conversion criteria must return to pressure at once");
    require(t.reason == TransitionReason::ConversionCriteriaLost, "reason must be conversion_criteria_lost");
    require(t.fallback == FallbackReason::ConversionCriteriaNotMet, "fallback must be conversion_criteria_not_met");

    for (int i = 0; i < 3; ++i)
        machine.update(conversion());
    require(machine.mode() == Mode::Convert, "convert must be re-entered after confirmation");

    Observation dangerous = conversion();
    dangerous.catastrophic_risk = 0.5;
    t = machine.update(dangerous);
    require(t.mode == Mode::Survive, "danger above the limit must return to survive");
    require(t.reason == TransitionReason::DangerRollback, "reason must be danger_rollback");
    require(t.fallback == FallbackReason::RiskLimitExceeded, "fallback must be risk_limit_exceeded");
}

/* { "責務": "test_release: 静穏な手数が続いたら Pressure から Survive へ戻ることを検証する", "処理": [ "Pressure にしてから静穏2手で Survive を確かめる" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_release() {
    ConversionStateMachine machine = make_machine();
    for (int i = 0; i < 3; ++i)
        machine.update(mistake());
    require(machine.mode() == Mode::Pressure, "setup must reach pressure");

    machine.update(calm());
    require(machine.mode() == Mode::Pressure, "one quiet ply must keep pressure");
    const Telemetry t = machine.update(calm());
    require(t.mode == Mode::Survive, "2 quiet plies must release pressure");
    require(t.reason == TransitionReason::MistakeReleased, "reason must be mistake_released");
}

/* { "責務": "test_safety_invariant: 疑似的な観測列でも危険超過時に Convert/Pressure に留まらず、遷移が許された辺だけで起きることを検証する", "処理": [ "決定的な線形合同法の列を流す", "各手の遷移を検査する" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_safety_invariant() {
    ConversionStateMachine machine = make_machine();
    std::uint32_t seed = 12345;
    Mode previous = Mode::Survive;
    for (int i = 0; i < 5000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        Observation observation;
        observation.catastrophic_risk = static_cast<double>((seed >> 8) % 101) / 100.0;
        observation.safety_margin = static_cast<double>((seed >> 12) % 101) / 100.0;
        observation.opponent_regret = static_cast<double>((seed >> 16) % 61) / 100.0;
        observation.conversion_confidence = static_cast<double>((seed >> 20) % 101) / 100.0;
        observation.winning_route_established = ((seed >> 4) & 1u) != 0;

        const Telemetry t = machine.update(observation);
        if (observation.catastrophic_risk > 0.1)
            require(t.mode == Mode::Survive, "danger above the limit must always be survive");
        require(t.mode != Mode::Convert || observation.catastrophic_risk <= 0.1,
                "convert must never hold while danger is above the limit");
        require(t.previous_mode == previous, "previous mode must match the last mode");

        // 許される遷移: Survive->Pressure, Pressure->Convert, Pressure->Survive, Convert->Pressure, 任意->Survive(危険)。
        const bool allowed = t.mode == previous || t.mode == Mode::Survive ||
                             (previous == Mode::Survive && t.mode == Mode::Pressure) ||
                             (previous == Mode::Pressure && t.mode == Mode::Convert) ||
                             (previous == Mode::Convert && t.mode == Mode::Pressure);
        require(allowed, "transition must follow the allowed edges");
        previous = t.mode;
    }
}

/* { "責務": "test_determinism_and_reset: 同じ列は同じ記録を返し、reset で初期状態へ戻ることを検証する", "処理": [ "同じ列を2回流して記録を比べる", "reset 後に Survive を確かめる" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_determinism_and_reset() {
    const std::vector<Observation> sequence = {mistake(),    mistake(),    mistake(),
                                               conversion(), conversion(), conversion()};
    ConversionStateMachine first = make_machine();
    ConversionStateMachine second = make_machine();
    for (const Observation& observation : sequence) {
        const Telemetry a = first.update(observation);
        const Telemetry b = second.update(observation);
        require(a.mode == b.mode && a.reason == b.reason && a.fallback == b.fallback,
                "same input must produce the same telemetry");
    }
    require(first.mode() == Mode::Convert, "sequence must reach convert");

    first.reset();
    require(first.mode() == Mode::Survive, "reset must return to survive");
}

/* { "責務": "test_invalid_input: 不正な観測・検出器 null・不正な閾値を拒否することを検証する", "処理": [ "NaN の危険度を拒否する", "null の検出器を拒否する" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_invalid_input() {
    ConversionStateMachine machine = make_machine();
    Observation bad = calm();
    bad.catastrophic_risk = std::nan("");
    bool rejected = false;
    try {
        machine.update(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN risk must be rejected");
    require(machine.mode() == Mode::Survive, "rejected observation must not change the state");

    rejected = false;
    try {
        ConversionStateMachine null_machine(deterministic_profile(), nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "null detector must be rejected");
}

/* { "責務": "test_names: 表示名が telemetry 用に安定していることを検証する", "処理": [ "代表値の名前を比べる" ], "引数": {}, "戻り値": "なし", "副作用": "なし", "エラー": "検証失敗で runtime_error" } */
void test_names() {
    require(kadoka::safe_conversion::mode_name(Mode::Convert) == "convert", "mode name must be convert");
    require(kadoka::safe_conversion::reason_name(TransitionReason::DangerRollback) == "danger_rollback",
            "reason name must be danger_rollback");
    require(kadoka::safe_conversion::fallback_name(FallbackReason::None) == "none", "fallback name must be none");
}

} // namespace

int main() {
    test_profile_and_validation();
    test_detector();
    test_hysteresis_and_conversion();
    test_convert_loss_and_rollback();
    test_release();
    test_safety_invariant();
    test_determinism_and_reset();
    test_invalid_input();
    test_names();
    return 0;
}
