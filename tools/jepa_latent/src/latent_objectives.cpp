#include "kadoka/jepa_latent/latent_objectives.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::jepa_latent {

namespace {

/* {"責務": "validate_same_size: 2つの潜在ベクトルの長さが等しいことを検査する", "処理": ["1: 長さが違えば例外を送出する"], "引数": {"a": "比較するベクトル", "b": "比較するベクトル", "where": "例外文に出す呼び出し元の名前"}, "戻り値": {}, "副作用": "なし", "エラー": "長さが違えば std::invalid_argument"} */
void validate_same_size(std::span<const double> a, std::span<const double> b, const std::string& where) {
    if (a.size() != b.size())
        throw std::invalid_argument(where + ": 潜在ベクトルの長さが一致しません");
}

} // namespace

/* {"責務": "ema_update: EMA教師の重みを online の重みへ近づける", "処理": ["1: 両者の長さと decay の範囲を検査する", "2: 各成分を decay * target + (1 - decay) * online で更新する"], "引数": {"target": "更新する教師の重み", "online": "参照する online の重み", "decay": "減衰率"}, "戻り値": {}, "副作用": "target を書き換える", "エラー": "長さが違う、または decay が範囲外なら std::invalid_argument"} */
void ema_update(std::span<double> target, std::span<const double> online, const double decay) {
    validate_same_size(target, online, "ema_update");
    // NaN もこの条件で弾く
    if (!(decay >= 0.0 && decay <= 1.0))
        throw std::invalid_argument("ema_update: decay は 0 以上 1 以下である必要があります");
    for (std::size_t i = 0; i < target.size(); ++i)
        target[i] = decay * target[i] + (1.0 - decay) * online[i];
}

/* {"責務": "prediction_loss: 予測の潜在表現と目標の潜在表現の二乗誤差の和を計算する", "処理": ["1: 長さが等しいことを検査する", "2: 成分ごとの差の二乗を足す"], "引数": {"predicted": "予測の潜在表現", "target": "目標の潜在表現（読み取るだけ）"}, "戻り値": {"loss": "二乗誤差の和"}, "副作用": "なし", "エラー": "長さが違えば std::invalid_argument"} */
double prediction_loss(std::span<const double> predicted, std::span<const double> target) {
    validate_same_size(predicted, target, "prediction_loss");
    double loss = 0.0;
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        const double diff = predicted[i] - target[i];
        loss += diff * diff;
    }
    return loss;
}

/* {"責務": "collapse_statistics: 同じ次元のベクトル群から、表現崩壊の検査の統計を計算する", "処理": ["1: 行数・次元・長さ・有限性・gamma を検査する", "2: 次元ごとの平均を引き、不偏共分散を求める", "3: 標準偏差を sqrt(分散 + kVarianceEpsilon) で求める", "4: max(0, gamma - 標準偏差) の平均を求める", "5: 非対角成分の二乗和を次元数で割る"], "引数": {"batch": "行がサンプル、列が潜在次元", "gamma": "分散の下限"}, "戻り値": {"stats": "検査の統計"}, "副作用": "なし", "エラー": "行数不足、次元0、長さ不一致、非有限値、gamma 負なら std::invalid_argument"} */
CollapseStats collapse_statistics(const std::vector<std::vector<double>>& batch, const double gamma) {
    const std::size_t rows = batch.size();
    if (rows < 2)
        throw std::invalid_argument("collapse_statistics: 行数は 2 以上が必要です");
    const std::size_t dim = batch[0].size();
    if (dim == 0)
        throw std::invalid_argument("collapse_statistics: 次元は 1 以上が必要です");
    if (!(gamma >= 0.0) || !std::isfinite(gamma))
        throw std::invalid_argument("collapse_statistics: gamma は 0 以上の有限値が必要です");
    for (const auto& row : batch) {
        if (row.size() != dim)
            throw std::invalid_argument("collapse_statistics: 各行の長さが一致しません");
        for (const double v : row) {
            if (!std::isfinite(v))
                throw std::invalid_argument("collapse_statistics: 非有限の値は扱えません");
        }
    }

    // 次元ごとの平均
    std::vector<double> mean(dim, 0.0);
    for (const auto& row : batch) {
        for (std::size_t d = 0; d < dim; ++d)
            mean[d] += row[d];
    }
    for (double& m : mean)
        m /= static_cast<double>(rows);

    // 不偏共分散（行列は行優先で dim * dim に並べる）
    std::vector<double> cov(dim * dim, 0.0);
    for (const auto& row : batch) {
        for (std::size_t i = 0; i < dim; ++i) {
            const double ci = row[i] - mean[i];
            for (std::size_t j = 0; j < dim; ++j)
                cov[i * dim + j] += ci * (row[j] - mean[j]);
        }
    }
    const double denom = static_cast<double>(rows - 1);
    for (double& c : cov)
        c /= denom;

    CollapseStats stats;
    stats.stddev.resize(dim);
    double hinge_sum = 0.0;
    for (std::size_t d = 0; d < dim; ++d) {
        stats.stddev[d] = std::sqrt(cov[d * dim + d] + kVarianceEpsilon);
        const double gap = gamma - stats.stddev[d];
        if (gap > 0.0)
            hinge_sum += gap;
    }
    stats.variance_hinge = hinge_sum / static_cast<double>(dim);

    double off_diagonal_sq = 0.0;
    for (std::size_t i = 0; i < dim; ++i) {
        for (std::size_t j = 0; j < dim; ++j) {
            if (i != j)
                off_diagonal_sq += cov[i * dim + j] * cov[i * dim + j];
        }
    }
    stats.covariance_penalty = off_diagonal_sq / static_cast<double>(dim);
    return stats;
}

} // namespace kadoka::jepa_latent
