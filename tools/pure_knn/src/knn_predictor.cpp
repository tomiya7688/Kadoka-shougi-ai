#include "kadoka/pure_knn/knn_predictor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::pure_knn {

namespace {

/*
{
  "責務": { "validate_config": "k近傍予測の設定が使える値かを検証する" },
  "引数": { "config": "検証する設定" },
  "エラー": { "std::invalid_argument": "k が 0、または epsilon が 0 以下・非有限の場合" }
}
*/
void validate_config(const KnnConfig& config) {
    if (config.k == 0) {
        throw std::invalid_argument("KnnConfig.k must be at least 1");
    }
    if (!std::isfinite(config.epsilon) || config.epsilon <= 0.0) {
        throw std::invalid_argument("KnnConfig.epsilon must be a finite positive value");
    }
}

/*
{
  "責務": { "validate_samples": "訓練データの次元・有限性・報酬の範囲を検証する" },
  "引数": { "samples": "検証する訓練データの列" },
  "戻り値": { "dimension": "全件に共通する特徴次元。索引が空なら 0" },
  "エラー": { "std::invalid_argument": "次元の不一致、特徴の非有限値、報酬が [-1,1] の外または非有限の場合" }
}
*/
std::size_t validate_samples(const std::vector<KnnSample>& samples) {
    if (samples.empty()) {
        return 0;
    }
    const std::size_t dimension = samples.front().features.size();
    if (dimension == 0) {
        throw std::invalid_argument("KnnSample.features must not be empty");
    }
    for (const KnnSample& sample : samples) {
        if (sample.features.size() != dimension) {
            throw std::invalid_argument("KnnSample.features dimensions must match");
        }
        for (const double value : sample.features) {
            if (!std::isfinite(value)) {
                throw std::invalid_argument("KnnSample.features must be finite");
            }
        }
        if (!std::isfinite(sample.target) || sample.target < -1.0 || sample.target > 1.0) {
            throw std::invalid_argument("KnnSample.target must be within [-1, 1]");
        }
    }
    return dimension;
}

/*
{
  "責務": { "fit_standardization": "特徴ごとの平均と標準偏差を求め、標準偏差が 0 の特徴は 1 に置き換える" },
  "処理": [
    "各次元の平均を全件から求める",
    "母標準偏差を求める。0 の次元は定数特徴なので、尺度を 1 として 0 除算と NaN を避ける"
  ],
  "引数": {
    "samples": "訓練データの列（次元は検証済み）",
    "dimension": "特徴の次元"
  },
  "戻り値": { "mean": "次元ごとの平均", "scale": "次元ごとの標準偏差（0 は 1 に置換）" },
  "副作用": { "なし": "引数は変更しない" }
}
*/
std::pair<std::vector<double>, std::vector<double>> fit_standardization(const std::vector<KnnSample>& samples,
                                                                        std::size_t dimension) {
    std::vector<double> mean(dimension, 0.0);
    std::vector<double> scale(dimension, 1.0);
    if (samples.empty()) {
        return {mean, scale};
    }
    const double count = static_cast<double>(samples.size());
    for (const KnnSample& sample : samples) {
        for (std::size_t i = 0; i < dimension; ++i) {
            mean[i] += sample.features[i];
        }
    }
    for (double& value : mean) {
        value /= count;
    }
    std::vector<double> variance(dimension, 0.0);
    for (const KnnSample& sample : samples) {
        for (std::size_t i = 0; i < dimension; ++i) {
            const double diff = sample.features[i] - mean[i];
            variance[i] += diff * diff;
        }
    }
    for (std::size_t i = 0; i < dimension; ++i) {
        const double sd = std::sqrt(variance[i] / count);
        scale[i] = sd > 0.0 ? sd : 1.0;
    }
    return {mean, scale};
}

/*
{
  "責務": { "squared_distance": "標準化済みの 2 つの特徴の二乗 L2 距離を求める" },
  "引数": {
    "lhs": "標準化済みの特徴",
    "rhs": "標準化済みの特徴（lhs と同じ次元）"
  },
  "戻り値": { "distance": "二乗 L2 距離。完全一致なら 0 になる" },
  "副作用": { "なし": "引数は変更しない" }
}
*/
double squared_distance(const std::vector<double>& lhs, const std::vector<double>& rhs) {
    double sum = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        const double diff = lhs[i] - rhs[i];
        sum += diff * diff;
    }
    return sum;
}

/*
{
  "責務": { "standardize": "問い合わせ特徴を索引の平均・尺度で標準化する" },
  "引数": {
    "query": "問い合わせの固定特徴",
    "mean": "索引の次元ごとの平均",
    "scale": "索引の次元ごとの尺度（0 にならないこと）"
  },
  "戻り値": { "standardized": "標準化された問い合わせ特徴" },
  "副作用": { "なし": "引数は変更しない" }
}
*/
std::vector<double> standardize(std::span<const double> query, const std::vector<double>& mean,
                                const std::vector<double>& scale) {
    std::vector<double> standardized(query.size());
    for (std::size_t i = 0; i < query.size(); ++i) {
        standardized[i] = (query[i] - mean[i]) / scale[i];
    }
    return standardized;
}

/*
{
  "責務": { "candidate_entry": "予測の候補 1 件（二乗距離と索引番号）を保持する" },
  "フィールド": {
    "squared": "標準化後の二乗 L2 距離",
    "index": "索引内の番号。距離が同点の時の決定順に使う"
  }
}
*/
struct CandidateEntry {
    double squared{0.0};
    std::size_t index{0};
};

/*
{
  "責務": { "candidate_precedes": "2 つの候補の並び順を決める。距離が小さい順、同点は索引番号の小さい順" },
  "引数": {
    "lhs": "比較する一方の候補",
    "rhs": "比較するもう一方の候補"
  },
  "戻り値": { "precedes": "lhs を rhs より前に並べるなら true" }
}
*/
bool candidate_precedes(const CandidateEntry& lhs, const CandidateEntry& rhs) {
    if (lhs.squared != rhs.squared) {
        return lhs.squared < rhs.squared;
    }
    return lhs.index < rhs.index;
}

} /* namespace */

KnnPredictor::KnnPredictor(std::vector<KnnSample> samples, KnnConfig config)
    : config_(config), dimension_(0), samples_(std::move(samples)) {
    validate_config(config_);
    dimension_ = validate_samples(samples_);
    auto [mean, scale] = fit_standardization(samples_, dimension_);
    mean_ = std::move(mean);
    scale_ = std::move(scale);
    for (KnnSample& sample : samples_) {
        sample.features = standardize(sample.features, mean_, scale_);
    }
}

KnnPrediction KnnPredictor::predict(std::span<const double> query,
                                    std::optional<std::uint64_t> excluded_game_id) const {
    if (samples_.empty()) {
        return KnnPrediction{};
    }
    if (query.size() != dimension_) {
        throw std::invalid_argument("query dimension must match the index dimension");
    }
    for (const double value : query) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("query features must be finite");
        }
    }
    const std::vector<double> standardized = standardize(query, mean_, scale_);

    std::vector<CandidateEntry> candidates;
    candidates.reserve(samples_.size());
    for (std::size_t i = 0; i < samples_.size(); ++i) {
        const KnnSample& sample = samples_[i];
        if (excluded_game_id && sample.game_id == *excluded_game_id) {
            continue;
        }
        candidates.push_back(CandidateEntry{squared_distance(sample.features, standardized), i});
    }
    if (candidates.empty()) {
        return KnnPrediction{};
    }

    std::vector<CandidateEntry> exact;
    for (const CandidateEntry& entry : candidates) {
        if (entry.squared == 0.0) {
            exact.push_back(entry);
        }
    }
    if (!exact.empty()) {
        double sum = 0.0;
        for (const CandidateEntry& entry : exact) {
            sum += samples_[entry.index].target;
        }
        KnnPrediction prediction;
        prediction.has_index = true;
        prediction.value = sum / static_cast<double>(exact.size());
        prediction.exact_match = true;
        prediction.neighbors_used = exact.size();
        return prediction;
    }

    const std::size_t used = std::min(config_.k, candidates.size());
    std::partial_sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(used), candidates.end(),
                      candidate_precedes);
    double weight_sum = 0.0;
    double weighted_sum = 0.0;
    for (std::size_t n = 0; n < used; ++n) {
        const CandidateEntry& entry = candidates[n];
        const double weight = 1.0 / (std::sqrt(entry.squared) + config_.epsilon);
        weight_sum += weight;
        weighted_sum += weight * samples_[entry.index].target;
    }

    KnnPrediction prediction;
    prediction.has_index = true;
    prediction.value = weighted_sum / weight_sum;
    prediction.exact_match = false;
    prediction.neighbors_used = used;
    return prediction;
}

std::size_t KnnPredictor::size() const {
    return samples_.size();
}

std::size_t KnnPredictor::dimension() const {
    return dimension_;
}

} /* namespace kadoka::pure_knn */
