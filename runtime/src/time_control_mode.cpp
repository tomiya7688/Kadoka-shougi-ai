#include "kadoka/runtime/time_control_mode.hpp"

#include <stdexcept>

namespace kadoka::shogi::runtime {

PlayerTimeControl make_time_control(TimeControlMode mode, std::chrono::milliseconds duration) {
    if (duration <= std::chrono::milliseconds::zero()) {
        throw std::invalid_argument("time control duration must be positive");
    }
    switch (mode) {
    case TimeControlMode::MainTimeOnly:
        return PlayerTimeControl{duration, std::chrono::milliseconds::zero()};
    case TimeControlMode::PerMove:
        return PlayerTimeControl{std::chrono::milliseconds::zero(), duration};
    }
    throw std::invalid_argument("unknown time control mode");
}

std::string_view to_string(TimeControlMode mode) noexcept {
    switch (mode) {
    case TimeControlMode::MainTimeOnly:
        return "main_time_only";
    case TimeControlMode::PerMove:
        return "per_move";
    }
    return "";
}

std::optional<TimeControlMode> parse_time_control_mode(std::string_view text) noexcept {
    if (text == "main_time_only") {
        return TimeControlMode::MainTimeOnly;
    }
    if (text == "per_move") {
        return TimeControlMode::PerMove;
    }
    return std::nullopt;
}

} // namespace kadoka::shogi::runtime
