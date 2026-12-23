#include "kadoka/safe_conversion/safe_conversion.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::safe_conversion {
namespace {

/* { "責務": "require_unit: 値が [0, 1] の有限値かを確かめる", "処理": [ "有限かつ範囲内かを検査する" ], "引数": { "value": "検査する値", "name": "エラー文に使う名前" }, "戻り値": "なし", "副作用": "なし", "エラー": "範囲外・非有限なら invalid_argument" } */
void require_unit(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be a finite value in [0, 1]");
}

/* { "責務": "require_nonnegative: 値が 0 以上の有限値かを確かめる", "処理": [ "有限かつ 0 以上かを検査する" ], "引数": { "value": "検査する値", "name": "エラー文に使う名前" }, "戻り値": "なし", "副作用": "なし", "エラー": "負または非有限なら invalid_argument" } */
void require_nonnegative(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be a finite value of 0 or more");
}

/* { "責務": "validate_observation: 観測の全項目の値域を検査する", "処理": [ "危険度・安全マージン・信頼度を [0, 1] で検査する", "後悔を 0 以上の有限値で検査する" ], "引数": { "observation": "検査する観測" }, "戻り値": "なし", "副作用": "なし", "エラー": "値域外なら invalid_argument" } */
void validate_observation(const Observation& observation) {
    require_unit(observation.catastrophic_risk, "catastrophic_risk");
    require_unit(observation.safety_margin, "safety_margin");
    require_nonnegative(observation.opponent_regret, "opponent_regret");
    require_unit(observation.conversion_confidence, "conversion_confidence");
}

/* { "責務": "criteria_met: 安全な転換条件（安全マージン・信頼度・勝ち筋）を満たすかを判定する", "処理": [ "3条件をすべて確かめる" ], "引数": { "config": "閾値", "observation": "検証済みの観測" }, "戻り値": "全条件を満たすならtrue", "副作用": "なし", "エラー": "なし" } */
bool criteria_met(const Config& config, const Observation& observation) {
    return observation.safety_margin >= config.min_safety_margin &&
           observation.conversion_confidence >= config.min_conversion_confidence &&
           observation.winning_route_established;
}

} // namespace

Config deterministic_profile() {
    Config config;
    config.risk_limit = 0.05;               // #380 仮の値（実測後に定義する）
    config.min_safety_margin = 0.2;         // #380 仮の値（実測後に定義する）
    config.min_conversion_confidence = 0.8; // #380 仮の値（実測後に定義する）
    config.confirm_plies = 3;               // #380 仮の値（実測後に定義する）
    config.release_plies = 2;               // #380 仮の値（実測後に定義する）
    return config;
}

void validate_config(const Config& config) {
    require_unit(config.risk_limit, "risk_limit");
    require_unit(config.min_safety_margin, "min_safety_margin");
    require_unit(config.min_conversion_confidence, "min_conversion_confidence");
    if (config.confirm_plies < 1)
        throw std::invalid_argument("confirm_plies must be 1 or more");
    if (config.release_plies < 1)
        throw std::invalid_argument("release_plies must be 1 or more");
}

RegretThresholdDetector::RegretThresholdDetector(const double regret_threshold) : threshold_(regret_threshold) {
    require_nonnegative(regret_threshold, "regret_threshold");
}

bool RegretThresholdDetector::is_mistake(const Observation& observation) const {
    return observation.opponent_regret >= threshold_;
}

ConversionStateMachine::ConversionStateMachine(Config config, std::unique_ptr<const OpponentMistakeDetector> detector)
    : config_(config), detector_(std::move(detector)) {
    validate_config(config_);
    if (!detector_)
        throw std::invalid_argument("detector must not be null");
}

Telemetry ConversionStateMachine::update(const Observation& observation) {
    validate_observation(observation);

    const Mode previous = mode_;
    const bool mistake = detector_->is_mistake(observation);
    const bool criteria = criteria_met(config_, observation);

    // 連続回数を更新する。一時的なノイズは回数を途切れさせるだけで、単独では遷移させない。
    mistake_streak_ = mistake ? mistake_streak_ + 1 : 0;
    quiet_streak_ = mistake ? 0 : quiet_streak_ + 1;
    conversion_streak_ = criteria ? conversion_streak_ + 1 : 0;

    TransitionReason reason = TransitionReason::Hold;
    FallbackReason fallback = FallbackReason::None;

    if (observation.catastrophic_risk > config_.risk_limit) {
        // 安全の不変条件: 危険の上限を超えた手は、攻めを続けずに全状態から Survive へ戻す（#380 既定の安全側の動作）。
        mode_ = Mode::Survive;
        reason = previous == Mode::Survive ? TransitionReason::Hold : TransitionReason::DangerRollback;
        fallback = FallbackReason::RiskLimitExceeded;
        mistake_streak_ = 0;
        quiet_streak_ = 0;
        conversion_streak_ = 0;
    } else {
        switch (mode_) {
        case Mode::Survive:
            if (mistake_streak_ >= config_.confirm_plies) {
                mode_ = Mode::Pressure;
                reason = TransitionReason::MistakeConfirmed;
                quiet_streak_ = 0;
            } else if (mistake_streak_ > 0) {
                fallback = FallbackReason::InsufficientConfirmation;
            }
            break;
        case Mode::Pressure:
            if (criteria && conversion_streak_ >= config_.confirm_plies) {
                mode_ = Mode::Convert;
                reason = TransitionReason::ConversionConfirmed;
            } else if (quiet_streak_ >= config_.release_plies) {
                mode_ = Mode::Survive;
                reason = TransitionReason::MistakeReleased;
                mistake_streak_ = 0;
                conversion_streak_ = 0;
            } else {
                fallback =
                    criteria ? FallbackReason::InsufficientConfirmation : FallbackReason::ConversionCriteriaNotMet;
            }
            break;
        case Mode::Convert:
            // 転換条件が崩れたら確認を待たずに Pressure へ戻し、再転換には確認回数を要する。
            if (!criteria) {
                mode_ = Mode::Pressure;
                reason = TransitionReason::ConversionCriteriaLost;
                fallback = FallbackReason::ConversionCriteriaNotMet;
                conversion_streak_ = 0;
            }
            break;
        }
    }

    Telemetry telemetry;
    telemetry.mode = mode_;
    telemetry.previous_mode = previous;
    telemetry.reason = reason;
    telemetry.fallback = fallback;
    telemetry.safety_margin = observation.safety_margin;
    telemetry.opponent_regret = observation.opponent_regret;
    telemetry.conversion_confidence = observation.conversion_confidence;
    telemetry.mistake_detected = mistake;
    return telemetry;
}

Mode ConversionStateMachine::mode() const noexcept {
    return mode_;
}

void ConversionStateMachine::reset() noexcept {
    mode_ = Mode::Survive;
    mistake_streak_ = 0;
    quiet_streak_ = 0;
    conversion_streak_ = 0;
}

std::string_view mode_name(const Mode mode) noexcept {
    switch (mode) {
    case Mode::Survive:
        return "survive";
    case Mode::Pressure:
        return "pressure";
    case Mode::Convert:
        return "convert";
    }
    return "unknown";
}

std::string_view reason_name(const TransitionReason reason) noexcept {
    switch (reason) {
    case TransitionReason::Hold:
        return "hold";
    case TransitionReason::MistakeConfirmed:
        return "mistake_confirmed";
    case TransitionReason::MistakeReleased:
        return "mistake_released";
    case TransitionReason::ConversionConfirmed:
        return "conversion_confirmed";
    case TransitionReason::ConversionCriteriaLost:
        return "conversion_criteria_lost";
    case TransitionReason::DangerRollback:
        return "danger_rollback";
    }
    return "unknown";
}

std::string_view fallback_name(const FallbackReason fallback) noexcept {
    switch (fallback) {
    case FallbackReason::None:
        return "none";
    case FallbackReason::RiskLimitExceeded:
        return "risk_limit_exceeded";
    case FallbackReason::InsufficientConfirmation:
        return "insufficient_confirmation";
    case FallbackReason::ConversionCriteriaNotMet:
        return "conversion_criteria_not_met";
    }
    return "unknown";
}

} // namespace kadoka::safe_conversion
