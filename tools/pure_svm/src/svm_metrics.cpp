#include "kadoka/svm/svm_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::svm {

double p95_nearest_rank(const std::vector<double>& samples) {
    if (samples.empty()) {
        throw std::invalid_argument("p95 の標本が空です");
    }
    // 標本の検査: NaN は順序が定まらないため拒否する
    for (const double sample : samples) {
        if (std::isnan(sample)) {
            throw std::invalid_argument("p95 の標本に NaN が含まれています");
        }
    }
    std::vector<double> sorted = samples;
    std::sort(sorted.begin(), sorted.end());
    // 順位 = ceil(0.95 × 件数)。整数演算で求め、1 から件数の範囲に収める
    const std::size_t count = sorted.size();
    std::size_t rank = (count * 95 + 99) / 100;
    if (rank == 0) {
        rank = 1;
    }
    return sorted[rank - 1];
}

std::size_t model_memory_bytes(const SvmModel& model) noexcept {
    // 本体の大きさに、各数値配列の要素数 × double のサイズを加える
    std::size_t bytes = sizeof(SvmModel);
    bytes += (model.standardizer.mean().size() + model.standardizer.scale().size()) * sizeof(double);
    bytes += model.weights.size() * sizeof(double);
    bytes += model.dual_coefs.size() * sizeof(double);
    // support vector は外側の配列と各行の配列の両方を数える
    bytes += model.support_vectors.size() * sizeof(std::vector<double>);
    for (const std::vector<double>& row : model.support_vectors) {
        bytes += row.size() * sizeof(double);
    }
    return bytes;
}

} // namespace kadoka::shogi::svm
