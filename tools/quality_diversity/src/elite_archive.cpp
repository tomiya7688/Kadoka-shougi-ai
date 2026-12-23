#include "kadoka/quality_diversity/elite_archive.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::qd {

EliteArchive::EliteArchive(std::vector<BehaviorAxis> axes, ArchiveOptions options)
    : axes_(std::move(axes)), options_(options) {
    cell_count_ = validate_behavior_axes(axes_);
    if (!std::isfinite(options_.fitness_floor)) {
        throw std::invalid_argument("fitness_floor must be finite");
    }
}

InsertOutcome EliteArchive::insert(std::string individual_id, double fitness, std::span<const double> descriptor) {
    if (individual_id.empty()) {
        throw std::invalid_argument("individual id must not be empty");
    }
    if (!std::isfinite(fitness)) {
        throw std::invalid_argument("fitness must be finite");
    }
    // 記述子の次元・有限性はここで検証される
    const std::uint64_t cell = behavior_cell_of(axes_, descriptor);

    // 同じIDが別のセルに居る場合は、同じ個体の二重保存になるため拒否する
    const auto known = ids_.find(individual_id);
    if (known != ids_.end() && known->second != cell) {
        throw std::invalid_argument("individual id is already stored in another cell");
    }

    Elite candidate;
    candidate.individual_id = individual_id;
    candidate.fitness = fitness;
    candidate.cell = cell;
    candidate.descriptor.assign(descriptor.begin(), descriptor.end());

    const auto slot = cells_.find(cell);
    if (slot == cells_.end()) {
        ids_[individual_id] = cell;
        cells_.emplace(cell, std::move(candidate));
        return InsertOutcome::added;
    }

    // 同じ強さなら先に入っていた個体を残す。置換は厳密に強い場合だけ行う
    if (!(fitness > slot->second.fitness)) {
        return InsertOutcome::kept_incumbent;
    }
    ids_.erase(slot->second.individual_id);
    ids_[individual_id] = cell;
    slot->second = std::move(candidate);
    return InsertOutcome::replaced;
}

std::vector<Elite> EliteArchive::elites() const {
    std::vector<Elite> result;
    result.reserve(cells_.size());
    for (const auto& entry : cells_) {
        result.push_back(entry.second);
    }
    return result;
}

std::optional<Elite> EliteArchive::elite_at(std::uint64_t cell) const {
    if (cell >= cell_count_) {
        throw std::invalid_argument("cell index must be less than the cell count");
    }
    const auto found = cells_.find(cell);
    if (found == cells_.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::size_t EliteArchive::occupied_cells() const {
    return cells_.size();
}

double EliteArchive::coverage() const {
    return static_cast<double>(cells_.size()) / static_cast<double>(cell_count_);
}

double EliteArchive::qd_score() const {
    double score = 0.0;
    // 昇順のセル順で加算し、同じ投入順なら同じ結果になるようにする
    for (const auto& entry : cells_) {
        score += entry.second.fitness - options_.fitness_floor;
    }
    return score;
}

double EliteArchive::descriptor_diversity() const {
    const std::size_t count = cells_.size();
    if (count < 2) {
        return 0.0;
    }

    // 各軸を幅で割り、0から1の尺度へそろえてから距離を測る
    std::vector<std::vector<double>> normalized;
    normalized.reserve(count);
    for (const auto& entry : cells_) {
        std::vector<double> point;
        point.reserve(axes_.size());
        for (std::size_t i = 0; i < axes_.size(); ++i) {
            point.push_back(entry.second.descriptor[i] / (axes_[i].max - axes_[i].min));
        }
        normalized.push_back(std::move(point));
    }

    double total = 0.0;
    std::size_t pairs = 0;
    for (std::size_t a = 0; a < count; ++a) {
        for (std::size_t b = a + 1; b < count; ++b) {
            double squared = 0.0;
            for (std::size_t i = 0; i < axes_.size(); ++i) {
                const double gap = normalized[a][i] - normalized[b][i];
                squared += gap * gap;
            }
            total += std::sqrt(squared);
            ++pairs;
        }
    }
    return total / static_cast<double>(pairs);
}

const std::vector<BehaviorAxis>& EliteArchive::axes() const {
    return axes_;
}

} // namespace kadoka::qd
