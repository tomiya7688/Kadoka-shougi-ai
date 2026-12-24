#include "kadoka/self_predictive/self_predictive.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>

namespace kadoka::self_predictive {

namespace {

// 値が有限（NaNと無限大でない）かを判定する。
bool is_finite(const double value) {
    return std::isfinite(value);
}

// 列の全成分が有限かを確認し、違反なら invalid_argument を送出する。
void require_finite(const std::span<const double> values, const char* name) {
    for (const double value : values) {
        if (!is_finite(value))
            throw std::invalid_argument(std::string(name) + " に非有限値があります");
    }
}

} // namespace

double squared_prediction_error(const std::span<const double> predicted, const std::span<const double> target) {
    // 空の入力と長さの不一致は損失が定まらないので拒否する
    if (predicted.empty())
        throw std::invalid_argument("予測が空です");
    if (predicted.size() != target.size())
        throw std::invalid_argument("予測と目標の長さが一致しません");
    require_finite(predicted, "予測");
    require_finite(target, "目標");

    // 成分ごとの差の二乗を足し合わせる
    double loss = 0.0;
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        const double diff = predicted[i] - target[i];
        loss += diff * diff;
    }
    return loss;
}

void ema_update(const std::span<double> target, const std::span<const double> online, const double decay) {
    // 全て検証してから書き換える（エラー時に target を変えないため）
    if (target.empty())
        throw std::invalid_argument("目標が空です");
    if (target.size() != online.size())
        throw std::invalid_argument("目標とオンライン値の長さが一致しません");
    if (!is_finite(decay) || decay < 0.0 || decay > 1.0)
        throw std::invalid_argument("減衰率は0以上1以下の有限値である必要があります");
    require_finite(target, "目標");
    require_finite(online, "オンライン値");

    // 指数移動平均: 目標を減衰率で残し、残りをオンライン値へ寄せる
    for (std::size_t i = 0; i < target.size(); ++i)
        target[i] = decay * target[i] + (1.0 - decay) * online[i];
}

double mean_dimension_variance(const std::span<const double> representations, const std::size_t dimension) {
    // 次元と行数の整合を先に確かめる
    if (dimension == 0)
        throw std::invalid_argument("次元数は1以上である必要があります");
    if (representations.size() % dimension != 0)
        throw std::invalid_argument("表現の長さが次元数の倍数ではありません");
    const std::size_t rows = representations.size() / dimension;
    if (rows < 2)
        throw std::invalid_argument("分散の計算には2行以上必要です");
    require_finite(representations, "表現");

    double total = 0.0;
    for (std::size_t d = 0; d < dimension; ++d) {
        // 次元 d の平均を求める
        double mean = 0.0;
        for (std::size_t r = 0; r < rows; ++r)
            mean += representations[r * dimension + d];
        mean /= static_cast<double>(rows);

        // 次元 d の母分散（行数で割る）を求める
        double variance = 0.0;
        for (std::size_t r = 0; r < rows; ++r) {
            const double diff = representations[r * dimension + d] - mean;
            variance += diff * diff;
        }
        variance /= static_cast<double>(rows);
        total += variance;
    }
    return total / static_cast<double>(dimension);
}

bool is_collapsed(const std::span<const double> representations, const std::size_t dimension,
                  const double variance_floor) {
    if (!is_finite(variance_floor) || variance_floor < 0.0)
        throw std::invalid_argument("分散の下限は0以上の有限値である必要があります");
    // 平均分散が下限を下回れば、表現がほぼ一点に潰れたとみなす
    return mean_dimension_variance(representations, dimension) < variance_floor;
}

double temporal_consistency_loss(const std::span<const double> predicted, const std::span<const double> target) {
    // 空・長さの不一致・非有限値を先に拒否する
    if (predicted.empty())
        throw std::invalid_argument("予測が空です");
    if (predicted.size() != target.size())
        throw std::invalid_argument("予測と目標の長さが一致しません");
    require_finite(predicted, "予測");
    require_finite(target, "目標");

    // 内積と両ノルムの二乗を同時に求める
    double dot = 0.0;
    double predicted_sq = 0.0;
    double target_sq = 0.0;
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        dot += predicted[i] * target[i];
        predicted_sq += predicted[i] * predicted[i];
        target_sq += target[i] * target[i];
    }
    // ノルムが0の向きは定まらないので拒否する
    if (predicted_sq == 0.0 || target_sq == 0.0)
        throw std::invalid_argument("ノルムが0のベクトルは使えません");

    // 負のコサイン類似度。丸め誤差で範囲を外れたら端に寄せる
    const double cosine = dot / (std::sqrt(predicted_sq) * std::sqrt(target_sq));
    return -std::clamp(cosine, -1.0, 1.0);
}

double future_outcome_cross_entropy(const std::span<const double> predicted, const std::span<const double> target) {
    // 空・長さの不一致・非有限値を先に拒否する
    if (predicted.empty())
        throw std::invalid_argument("予測分布が空です");
    if (predicted.size() != target.size())
        throw std::invalid_argument("予測と目標の長さが一致しません");
    require_finite(predicted, "予測");
    require_finite(target, "目標");

    // 分布の条件: 目標は0以上、予測は正（log が定まるため）、両者の総和は1
    double predicted_sum = 0.0;
    double target_sum = 0.0;
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        if (target[i] < 0.0)
            throw std::invalid_argument("目標分布に負の成分があります");
        if (predicted[i] <= 0.0)
            throw std::invalid_argument("予測分布は各成分が正である必要があります");
        predicted_sum += predicted[i];
        target_sum += target[i];
    }
    if (std::abs(predicted_sum - 1.0) > kOutcomeSumTolerance || std::abs(target_sum - 1.0) > kOutcomeSumTolerance)
        throw std::invalid_argument("分布の総和が1ではありません");

    // 目標が正の成分だけ -target * log(predicted) を足す
    double loss = 0.0;
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        if (target[i] > 0.0)
            loss -= target[i] * std::log(predicted[i]);
    }
    return loss;
}

} // namespace kadoka::self_predictive
