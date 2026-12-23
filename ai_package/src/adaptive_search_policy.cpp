#include "kadoka/ai_package/adaptive_search_policy.hpp"

#include <cmath>
#include <cstdint>
#include <utility>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": {
    "validate_convergence_config": "収束の条件が仕様に合うかを検査する"
  },
  "処理": [
    "1: 確信度の下限がNaNでなく0から1の範囲内かを確かめる",
    "2: 評価値の変動の上限が0以上かを確かめる",
    "3: 連続回数が1以上かを確かめる"
  ],
  "引数": {
    "config": "検査する収束の条件"
  },
  "副作用": {
    "なし": "設定は変更しない"
  },
  "エラー": {
    "InvalidMinConfidence": "確信度の下限がNaNまたは範囲外",
    "NegativeScoreDelta": "評価値の変動の上限が負",
    "ZeroStableIterations": "連続回数が0"
  }
}
*/
void validate_convergence_config(const ConvergenceConfig& config) {
    if (std::isnan(config.min_confidence) || config.min_confidence < 0.0 || config.min_confidence > 1.0) {
        throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::InvalidMinConfidence,
                                        "convergence.min_confidence", "確信度の下限は0以上1以下で、NaNは不可です");
    }
    if (config.max_score_delta_cp < 0) {
        throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::NegativeScoreDelta,
                                        "convergence.max_score_delta_cp", "評価値の変動の上限は0以上です");
    }
    if (config.stable_iterations == 0) {
        throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::ZeroStableIterations,
                                        "convergence.stable_iterations", "連続回数は1以上です");
    }
}

/*
{
  "責務": {
    "check_confidence": "確信度が与えられていれば、NaNと範囲外を拒否する"
  },
  "処理": [
    "1: 確信度が無ければ何もしない",
    "2: NaNまたは0から1の範囲外なら例外にする"
  ],
  "引数": {
    "confidence": "検査する確信度（無ければnullopt）"
  },
  "副作用": {
    "なし": "状態は変えない"
  },
  "エラー": {
    "InvalidConfidence": "確信度がNaNまたは0から1の範囲外"
  }
}
*/
void check_confidence(const std::optional<double>& confidence) {
    if (!confidence) {
        return;
    }
    const double value = *confidence;
    if (std::isnan(value) || value < 0.0 || value > 1.0) {
        throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::InvalidConfidence, "confidence",
                                        "確信度は0以上1以下で、NaNは不可です");
    }
}

/* clang-format off */
}
/* clang-format on */

AdaptiveSearchPolicyError::AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode code, std::string field,
                                                     const std::string& message)
    : std::invalid_argument(message), code_(code), field_(std::move(field)) {}

std::string_view to_string(SearchStopMode mode) noexcept {
    switch (mode) {
    case SearchStopMode::Time:
        return "time";
    case SearchStopMode::Convergence:
        return "con";
    case SearchStopMode::Full:
        return "inf";
    }
    return "unknown";
}

std::string_view to_string(AdaptiveStopReason reason) noexcept {
    switch (reason) {
    case AdaptiveStopReason::None:
        return "none";
    case AdaptiveStopReason::TimeLimit:
        return "time_limit";
    case AdaptiveStopReason::Converged:
        return "converged";
    }
    return "unknown";
}

std::string_view to_string(AdaptiveSearchPolicyErrorCode code) noexcept {
    switch (code) {
    case AdaptiveSearchPolicyErrorCode::MissingTimeLimit:
        return "MissingTimeLimit";
    case AdaptiveSearchPolicyErrorCode::NonPositiveTimeLimit:
        return "NonPositiveTimeLimit";
    case AdaptiveSearchPolicyErrorCode::TimeLimitNotAllowed:
        return "TimeLimitNotAllowed";
    case AdaptiveSearchPolicyErrorCode::NodeOrDepthLimitInFull:
        return "NodeOrDepthLimitInFull";
    case AdaptiveSearchPolicyErrorCode::InvalidMinConfidence:
        return "InvalidMinConfidence";
    case AdaptiveSearchPolicyErrorCode::NegativeScoreDelta:
        return "NegativeScoreDelta";
    case AdaptiveSearchPolicyErrorCode::ZeroStableIterations:
        return "ZeroStableIterations";
    case AdaptiveSearchPolicyErrorCode::InvalidConfidence:
        return "InvalidConfidence";
    case AdaptiveSearchPolicyErrorCode::NullClock:
        return "NullClock";
    }
    return "unknown";
}

void validate_adaptive_search_policy(const AdaptiveSearchPolicy& policy) {
    switch (policy.mode) {
    case SearchStopMode::Time:
        if (!policy.time_limit) {
            throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::MissingTimeLimit, "time_limit",
                                            "time モードには時間上限が必要です");
        }
        if (policy.time_limit->count() <= 0) {
            throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::NonPositiveTimeLimit, "time_limit",
                                            "時間上限は正の値である必要があります");
        }
        validate_convergence_config(policy.convergence);
        return;
    case SearchStopMode::Convergence:
        if (policy.time_limit) {
            throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::TimeLimitNotAllowed, "time_limit",
                                            "con モードは時間上限を持てません");
        }
        validate_convergence_config(policy.convergence);
        return;
    case SearchStopMode::Full:
        if (policy.time_limit) {
            throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::TimeLimitNotAllowed, "time_limit",
                                            "inf モードは時間上限を持てません");
        }
        if (policy.node_limit || policy.depth_limit) {
            throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::NodeOrDepthLimitInFull, "node_limit",
                                            "inf モードはノード上限と深さ上限を指定できません");
        }
        return;
    }
}

ConvergenceDetector::ConvergenceDetector(ConvergenceConfig config) : config_(config) {
    validate_convergence_config(config_);
}

bool ConvergenceDetector::observe(const ConvergenceObservation& observation) {
    check_confidence(observation.confidence);

    if (!previous_move_ || !previous_score_) {
        /* 初回は比較対象が無いので、安定回数を0にして直前値だけを記録する */
        stable_ = 0;
    } else {
        const std::int64_t delta = static_cast<std::int64_t>(observation.score_cp) - *previous_score_;
        const std::int64_t abs_delta = delta < 0 ? -delta : delta;
        const bool same_move = *previous_move_ == observation.best_move;
        const bool score_stable = abs_delta <= config_.max_score_delta_cp;
        const bool confident = observation.confidence && *observation.confidence >= config_.min_confidence;
        if (same_move && score_stable && confident) {
            ++stable_;
        } else {
            stable_ = 0;
        }
    }

    previous_move_ = observation.best_move;
    previous_score_ = observation.score_cp;
    return stable_ >= config_.stable_iterations;
}

AdaptiveStopController::AdaptiveStopController(AdaptiveSearchPolicy policy, MillisecondClock clock)
    : policy_(std::move(policy)) {
    validate_adaptive_search_policy(policy_);
    if (policy_.mode == SearchStopMode::Time) {
        if (!clock) {
            throw AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode::NullClock, "clock",
                                            "time モードには時計が必要です");
        }
        TimeStopConfig time_config;
        time_config.budget = policy_.time_limit;
        time_.emplace(time_config, std::move(clock));
    }
    if (policy_.mode != SearchStopMode::Full) {
        convergence_.emplace(policy_.convergence);
    }
}

AdaptiveStopReason AdaptiveStopController::observe(const ConvergenceObservation& observation) {
    /* 停止後は状態を更新せず、同じ理由を返す */
    if (reason_ != AdaptiveStopReason::None) {
        return reason_;
    }
    /* inf は収束・確信度・時間では止まらない */
    if (policy_.mode == SearchStopMode::Full) {
        return AdaptiveStopReason::None;
    }

    const bool time_up = time_.has_value() && time_->evaluate().stop;
    const bool converged = convergence_->observe(observation);
    if (time_up) {
        reason_ = AdaptiveStopReason::TimeLimit;
    } else if (converged) {
        reason_ = AdaptiveStopReason::Converged;
    }
    return reason_;
}

std::uint32_t AdaptiveStopController::stable_count() const noexcept {
    return convergence_.has_value() ? convergence_->stable_count() : 0;
}

/* clang-format off */
}
/* clang-format on */
