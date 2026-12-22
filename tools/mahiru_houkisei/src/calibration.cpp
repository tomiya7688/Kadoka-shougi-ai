#include "kadoka/mahiru/calibration.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::mahiru {
namespace {

// log-loss の計算で log(0) を避けるための下限
constexpr double kLogEpsilon = 1e-15;

} // namespace

WinCalibrationReport measure_win_calibration(std::span<const WinSample> samples, const std::size_t bins) {
    if (samples.empty())
        throw std::invalid_argument("校正の対象が空です");
    if (bins == 0)
        throw std::invalid_argument("ECE のビン数は1以上である必要があります");

    std::vector<double> bin_predicted(bins, 0.0);
    std::vector<double> bin_observed(bins, 0.0);
    std::vector<std::size_t> bin_count(bins, 0);
    double sum_predicted = 0.0;
    double sum_observed = 0.0;
    double brier = 0.0;
    double log_loss = 0.0;

    for (const WinSample& sample : samples) {
        const double p = sample.predicted_win_probability;
        if (!std::isfinite(p) || p < 0.0 || p > 1.0)
            throw std::invalid_argument("予測勝率は [0, 1] の有限値である必要があります");
        const double y = sample.actual == ActualResult::Win ? 1.0 : 0.0;
        sum_predicted += p;
        sum_observed += y;
        brier += (p - y) * (p - y);
        const double clamped = std::clamp(p, kLogEpsilon, 1.0 - kLogEpsilon);
        log_loss -= y * std::log(clamped) + (1.0 - y) * std::log(1.0 - clamped);

        const auto bin = std::min(bins - 1, static_cast<std::size_t>(std::floor(p * static_cast<double>(bins))));
        bin_predicted[bin] += p;
        bin_observed[bin] += y;
        bin_count[bin] += 1;
    }

    const double n = static_cast<double>(samples.size());
    double ece = 0.0;
    for (std::size_t b = 0; b < bins; ++b) {
        if (bin_count[b] == 0)
            continue;
        const double count = static_cast<double>(bin_count[b]);
        const double mean_predicted = bin_predicted[b] / count;
        const double observed_rate = bin_observed[b] / count;
        ece += (count / n) * std::fabs(mean_predicted - observed_rate);
    }

    WinCalibrationReport report;
    report.count = samples.size();
    report.mean_predicted_win = sum_predicted / n;
    report.observed_win_rate = sum_observed / n;
    report.brier_score = brier / n;
    report.log_loss = log_loss / n;
    report.expected_calibration_error = ece;
    return report;
}

double quantile_coverage(std::span<const QuantileSample> samples, const double q) {
    if (samples.empty())
        throw std::invalid_argument("カバレッジの対象が空です");
    if (!std::isfinite(q) || q <= 0.0 || q > 1.0)
        throw std::invalid_argument("q は (0, 1] の範囲である必要があります");

    std::size_t covered = 0;
    for (const QuantileSample& sample : samples) {
        validate_distribution(sample.distribution);
        if (!std::isfinite(sample.actual_value) || sample.actual_value < -1.0 || sample.actual_value > 1.0)
            throw std::invalid_argument("実際の値は [-1, 1] の有限値である必要があります");
        if (sample.actual_value <= quantile_value(sample.distribution, q))
            ++covered;
    }
    return static_cast<double>(covered) / static_cast<double>(samples.size());
}

} // namespace kadoka::mahiru
