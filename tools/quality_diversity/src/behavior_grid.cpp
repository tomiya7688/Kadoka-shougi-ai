#include "kadoka/quality_diversity/behavior_grid.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace kadoka::qd {

namespace {

/*
{
  "責務": {
    "axis_bin_index": "1軸の値を等幅分割の添字へ変換する"
  },
  "処理": [
    "値が min 以下なら0、max 以上なら末尾の添字を返す",
    "それ以外は (v - min) / (max - min) * bins の床を求め、末尾の添字で頭打ちにする"
  ],
  "引数": {
    "axis": "検証済みの軸定義",
    "value": "有限な記述子の値"
  },
  "戻り値": {
    "index": "0以上 bins 未満の添字"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::uint32_t axis_bin_index(const BehaviorAxis& axis, double value) {
    if (value <= axis.min) {
        return 0;
    }
    if (value >= axis.max) {
        return axis.bins - 1;
    }
    const double scaled = (value - axis.min) / (axis.max - axis.min) * static_cast<double>(axis.bins);
    const auto index = static_cast<std::uint64_t>(std::floor(scaled));
    // 浮動小数点の誤差で bins 以上になった場合も末尾へ寄せる
    if (index >= axis.bins) {
        return axis.bins - 1;
    }
    return static_cast<std::uint32_t>(index);
}

} // namespace

std::uint64_t validate_behavior_axes(std::span<const BehaviorAxis> axes) {
    if (axes.empty()) {
        throw std::invalid_argument("behavior axes must not be empty");
    }
    std::uint64_t cell_count = 1;
    for (const BehaviorAxis& axis : axes) {
        if (axis.name.empty()) {
            throw std::invalid_argument("behavior axis name must not be empty");
        }
        if (!std::isfinite(axis.min) || !std::isfinite(axis.max) || !(axis.min < axis.max)) {
            throw std::invalid_argument("behavior axis range must be finite with min < max");
        }
        // max - min が無限大になると添字計算が破綻するため、範囲の幅も有限である必要がある
        if (!std::isfinite(axis.max - axis.min)) {
            throw std::invalid_argument("behavior axis width must be finite");
        }
        if (axis.bins == 0) {
            throw std::invalid_argument("behavior axis bins must be at least 1");
        }
        if (cell_count > std::numeric_limits<std::uint64_t>::max() / axis.bins) {
            throw std::invalid_argument("behavior grid cell count overflows uint64");
        }
        cell_count *= axis.bins;
    }
    return cell_count;
}

std::uint64_t behavior_cell_of(std::span<const BehaviorAxis> axes, std::span<const double> descriptor) {
    static_cast<void>(validate_behavior_axes(axes));
    if (descriptor.size() != axes.size()) {
        throw std::invalid_argument("descriptor dimension must match behavior axes");
    }
    std::uint64_t cell = 0;
    for (std::size_t i = 0; i < axes.size(); ++i) {
        if (!std::isfinite(descriptor[i])) {
            throw std::invalid_argument("descriptor values must be finite");
        }
        // 先頭の軸を最上位とする混合基数で連結する
        cell = cell * axes[i].bins + axis_bin_index(axes[i], descriptor[i]);
    }
    return cell;
}

std::vector<std::uint32_t> behavior_cell_coordinates(std::span<const BehaviorAxis> axes, std::uint64_t cell) {
    const std::uint64_t cell_count = validate_behavior_axes(axes);
    if (cell >= cell_count) {
        throw std::invalid_argument("cell index must be less than the cell count");
    }
    std::vector<std::uint32_t> coordinates(axes.size(), 0);
    // 末尾の軸から順に剰余を取り出して逆変換する
    std::uint64_t rest = cell;
    for (std::size_t i = axes.size(); i > 0; --i) {
        const std::uint64_t bins = axes[i - 1].bins;
        coordinates[i - 1] = static_cast<std::uint32_t>(rest % bins);
        rest /= bins;
    }
    return coordinates;
}

} // namespace kadoka::qd
