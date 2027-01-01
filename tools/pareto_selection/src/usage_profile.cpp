#include "kadoka/pareto_selection/usage_profile.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::pareto_selection {

Direction axis_direction(Axis axis) {
    switch (axis) {
    case Axis::Strength:
    case Axis::Diversity:
    case Axis::Robustness:
        return Direction::Maximize;
    case Axis::Latency:
    case Axis::Memory:
    case Axis::Energy:
    case Axis::Calibration:
        return Direction::Minimize;
    }
    throw std::invalid_argument("unknown axis");
}

std::vector<Axis> profile_axes(Profile profile) {
    switch (profile) {
    case Profile::Fast:
        return {Axis::Strength, Axis::Latency, Axis::Memory, Axis::Energy};
    case Profile::Standard:
        return {Axis::Strength, Axis::Latency, Axis::Memory, Axis::Energy, Axis::Robustness};
    case Profile::Strong:
        return {Axis::Strength, Axis::Calibration, Axis::Robustness};
    case Profile::Research:
        return {Axis::Strength,    Axis::Latency,   Axis::Memory,    Axis::Energy,
                Axis::Calibration, Axis::Diversity, Axis::Robustness};
    }
    throw std::invalid_argument("unknown profile");
}

std::vector<std::size_t> profile_front(std::span<const std::vector<double>> candidates, Profile profile) {
    // 先に全候補の軸数を検査し、途中で失敗して一部だけ処理される状態を避ける。
    for (const std::vector<double>& candidate : candidates) {
        if (candidate.size() != kAxisCount)
            throw std::invalid_argument("candidate must have one value per axis");
    }

    const std::vector<Axis> axes = profile_axes(profile);
    std::vector<Direction> directions;
    directions.reserve(axes.size());
    for (const Axis axis : axes)
        directions.push_back(axis_direction(axis));

    // 用途が使う軸の値だけを、宣言順に取り出す。
    std::vector<std::vector<double>> projected;
    projected.reserve(candidates.size());
    for (const std::vector<double>& candidate : candidates) {
        std::vector<double> values;
        values.reserve(axes.size());
        for (const Axis axis : axes)
            values.push_back(candidate[static_cast<std::size_t>(axis)]);
        projected.push_back(std::move(values));
    }
    return pareto_front(projected, directions);
}

} // namespace kadoka::pareto_selection
