#include "kadoka/merry_slime/confidence_estimator.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::merry_slime {
namespace {

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 移動元・移動先・打つ駒・成りが全て同じならtrue]
// }
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [clamp01: 値を0以上1以下へ丸める],
//   引数: [value: 丸める値],
//   戻り値: [clamped: 0以上1以下の値]
// }
double clamp01(const double value) {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

ConfidenceEstimator::ConfidenceEstimator(ConfidenceConfig config) : config_(config) {
    if (config_.min_depth < 1)
        throw std::invalid_argument("min_depth must be at least 1");
    if (config_.required_stable_depths < 1)
        throw std::invalid_argument("required_stable_depths must be at least 1");
    if (!std::isfinite(config_.full_gap) || config_.full_gap <= 0.0)
        throw std::invalid_argument("full_gap must be finite and positive");
}

std::string_view ConfidenceEstimator::version() const noexcept {
    return kDecisionConfidenceVersion;
}

const ConfidenceConfig& ConfidenceEstimator::config() const noexcept {
    return config_;
}

double ConfidenceEstimator::estimate(const std::vector<DepthSnapshot>& history) const {
    if (history.empty())
        return 0.0;
    const DepthSnapshot& latest = history.back();
    // 最低深さ未満では確信度停止を許さない。
    if (latest.completed_depth < config_.min_depth || !latest.best.has_value())
        return 0.0;

    // 2位が無い場合は比較できないため、gap項を0として安全側に倒す。
    double gap_term = 0.0;
    if (latest.second_score.has_value())
        gap_term = clamp01((latest.best_score - *latest.second_score) / config_.full_gap);

    // 最善手が末尾から連続して一致した深さ数で安定性を測る。
    int stable_depths = 0;
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        if (!it->best.has_value() || !same_move(*it->best, *latest.best))
            break;
        ++stable_depths;
    }
    const double stable_term = clamp01(static_cast<double>(stable_depths) / config_.required_stable_depths);

    return std::min(gap_term, stable_term);
}

} // namespace kadoka::merry_slime
