#include "kadoka/self_predictive/self_predictive.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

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

double legal_action_bce(const std::span<const double> predicted, const std::span<const std::size_t> legal_indices) {
    // 空と非有限値を先に拒否する
    if (predicted.empty())
        throw std::invalid_argument("行動の予測が空です");
    require_finite(predicted, "行動の予測");

    // 各成分は確率なので開区間(0,1)。log(p) と log(1-p) が定まるための条件
    for (const double probability : predicted) {
        if (probability <= 0.0 || probability >= 1.0)
            throw std::invalid_argument("行動の予測は開区間(0,1)である必要があります");
    }

    // 合法手の添字は範囲内で重複しないこと（重複は二重計上になるため拒否する）
    std::vector<std::size_t> sorted(legal_indices.begin(), legal_indices.end());
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        if (sorted[i] >= predicted.size())
            throw std::invalid_argument("合法手の添字が行動数の範囲外です");
        if (i > 0 && sorted[i] == sorted[i - 1])
            throw std::invalid_argument("合法手の添字が重複しています");
    }

    // 全行動について、合法なら log(p)、非合法なら log(1-p) の負値を足し、行動数で割る
    std::vector<bool> legal(predicted.size(), false);
    for (const std::size_t index : sorted)
        legal[index] = true;
    double loss = 0.0;
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        loss -= legal[i] ? std::log(predicted[i]) : std::log(1.0 - predicted[i]);
    }
    return loss / static_cast<double>(predicted.size());
}

double masked_token_cross_entropy(const std::span<const double> probabilities, const std::size_t vocabulary_size,
                                  const std::span<const std::size_t> targets,
                                  const std::span<const std::size_t> masked_positions) {
    // 語彙数は1以上。確率列は位置数 × 語彙数の長さでなければならない
    if (vocabulary_size == 0)
        throw std::invalid_argument("語彙数は1以上である必要があります");
    if (probabilities.empty() || probabilities.size() % vocabulary_size != 0)
        throw std::invalid_argument("確率列の長さが語彙数の倍数ではありません");
    const std::size_t positions = probabilities.size() / vocabulary_size;
    if (targets.size() != positions)
        throw std::invalid_argument("目標トークンの数が位置数と一致しません");
    if (masked_positions.empty())
        throw std::invalid_argument("マスク位置が空です");
    require_finite(probabilities, "確率");

    // 各位置の分布は正の成分で、総和が1でなければならない
    for (std::size_t position = 0; position < positions; ++position) {
        double row_sum = 0.0;
        for (std::size_t token = 0; token < vocabulary_size; ++token) {
            const double probability = probabilities[position * vocabulary_size + token];
            if (probability <= 0.0)
                throw std::invalid_argument("確率分布は各成分が正である必要があります");
            row_sum += probability;
        }
        if (std::abs(row_sum - 1.0) > kOutcomeSumTolerance)
            throw std::invalid_argument("確率分布の総和が1ではありません");
        if (targets[position] >= vocabulary_size)
            throw std::invalid_argument("目標トークンが語彙数の範囲外です");
    }

    // マスク位置は範囲内で重複しないこと
    std::vector<std::size_t> sorted(masked_positions.begin(), masked_positions.end());
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        if (sorted[i] >= positions)
            throw std::invalid_argument("マスク位置が位置数の範囲外です");
        if (i > 0 && sorted[i] == sorted[i - 1])
            throw std::invalid_argument("マスク位置が重複しています");
    }

    // マスク位置ごとに正解トークンの負の対数確率を足し、位置数で割る
    double loss = 0.0;
    for (const std::size_t position : sorted)
        loss -= std::log(probabilities[position * vocabulary_size + targets[position]]);
    return loss / static_cast<double>(sorted.size());
}

} // namespace kadoka::self_predictive
