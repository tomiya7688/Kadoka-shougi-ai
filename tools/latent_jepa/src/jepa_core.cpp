#include "kadoka/latent_jepa/jepa_core.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace kadoka::latent_jepa {
namespace {

/* 標準偏差の平方根の内側に足す下駄。分散が0に近くても勾配を有限に保つ */
constexpr double kVarianceEpsilon = 1e-4;

/* 2^-53。64bit 乱数の上位53bitを [0, 1) に写すための係数 */
constexpr double kUnitScale = 0x1.0p-53;

/* 有限値でない要素を含むか調べる */
bool contains_non_finite(std::span<const double> values) {
    return std::any_of(values.begin(), values.end(), [](double v) { return !std::isfinite(v); });
}

/* 件数と有限性を検査し、違えば invalid_argument を投げる */
void require_vector(std::span<const double> values, std::size_t expected, const std::string& name) {
    if (values.size() != expected) {
        throw std::invalid_argument(name + " の件数が一致しません");
    }
    if (contains_non_finite(values)) {
        throw std::invalid_argument(name + " に非有限値が含まれます");
    }
}

/* 有限の正値かを調べる */
bool is_positive_finite(double value) {
    return std::isfinite(value) && value > 0.0;
}

/* 有限の非負値かを調べる */
bool is_non_negative_finite(double value) {
    return std::isfinite(value) && value >= 0.0;
}

/* splitmix64 で状態を進め、64bit の乱数を返す（決定的で処理系に依存しない） */
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* [-bound, bound) の一様乱数を返す */
double uniform_symmetric(std::uint64_t& state, double bound) {
    const double u = static_cast<double>(next_random(state) >> 11) * kUnitScale;
    return (2.0 * u - 1.0) * bound;
}

/* 行優先の行列 m（rows × cols）と列ベクトル x の積を返す */
std::vector<double> matvec(const std::vector<double>& m, std::size_t rows, std::size_t cols,
                           std::span<const double> x) {
    std::vector<double> y(rows, 0.0);
    for (std::size_t r = 0; r < rows; ++r) {
        double sum = 0.0;
        for (std::size_t c = 0; c < cols; ++c) {
            sum += m[r * cols + c] * x[c];
        }
        y[r] = sum;
    }
    return y;
}

}  // namespace

LatentJepa::LatentJepa(const LatentJepaConfig& config) : config_(config) {
    if (config.input_dim == 0) {
        throw std::invalid_argument("input_dim は1以上である必要があります");
    }
    if (config.latent_dim < 2) {
        throw std::invalid_argument("latent_dim は2以上である必要があります");
    }
    if (!is_positive_finite(config.learning_rate)) {
        throw std::invalid_argument("learning_rate は正の有限値である必要があります");
    }
    if (!std::isfinite(config.ema_momentum) || config.ema_momentum < 0.0 || config.ema_momentum >= 1.0) {
        throw std::invalid_argument("ema_momentum は [0, 1) の有限値である必要があります");
    }
    if (!is_positive_finite(config.variance_target)) {
        throw std::invalid_argument("variance_target は正の有限値である必要があります");
    }
    if (!is_non_negative_finite(config.variance_weight) || !is_non_negative_finite(config.covariance_weight) ||
        !is_non_negative_finite(config.invariance_weight)) {
        throw std::invalid_argument("損失の重みは0以上の有限値である必要があります");
    }

    const std::size_t latent = config.latent_dim;
    const std::size_t predictor_in = latent + config.action_dim;

    /* 初期重みは seed から決定的に作る。範囲は fan-in の逆平方根（一般的な線形層の既定） */
    std::uint64_t state = config.seed;
    const double encoder_bound = 1.0 / std::sqrt(static_cast<double>(config.input_dim));
    encoder_.resize(latent * config.input_dim);
    for (double& w : encoder_) {
        w = uniform_symmetric(state, encoder_bound);
    }
    const double predictor_bound = 1.0 / std::sqrt(static_cast<double>(predictor_in));
    predictor_.resize(latent * predictor_in);
    for (double& w : predictor_) {
        w = uniform_symmetric(state, predictor_bound);
    }
    /* EMA 教師は開始時点のオンライン重みを複製する */
    target_ = encoder_;
}

const LatentJepaConfig& LatentJepa::config() const noexcept {
    return config_;
}

std::vector<double> LatentJepa::encode(std::span<const double> observation) const {
    require_vector(observation, config_.input_dim, "observation");
    return matvec(encoder_, config_.latent_dim, config_.input_dim, observation);
}

std::vector<double> LatentJepa::predict(std::span<const double> latent,
                                        std::span<const double> action) const {
    require_vector(latent, config_.latent_dim, "latent");
    require_vector(action, config_.action_dim, "action");
    /* 予測器の入力は [潜在; 行動] の連結 */
    std::vector<double> input(latent.begin(), latent.end());
    input.insert(input.end(), action.begin(), action.end());
    return matvec(predictor_, config_.latent_dim, input.size(), input);
}

Gradients LatentJepa::compute_gradients(std::span<const Transition> batch) const {
    if (batch.size() < 2) {
        throw std::invalid_argument("batch は2件以上である必要があります");
    }
    const std::size_t count = batch.size();
    const std::size_t latent = config_.latent_dim;
    const std::size_t input = config_.input_dim;
    const std::size_t action = config_.action_dim;
    const std::size_t predictor_in = latent + action;
    const double inv_count = 1.0 / static_cast<double>(count);
    const double inv_dim = 1.0 / static_cast<double>(latent);
    const double dof = static_cast<double>(count - 1);

    /* 前向き計算: z（オンライン潜在）、u（予測器入力）、gp（予測誤差の勾配）を各遷移について作る */
    std::vector<std::vector<double>> z(count);
    std::vector<std::vector<double>> u(count);
    std::vector<std::vector<double>> gp(count);
    double invariance = 0.0;
    for (std::size_t b = 0; b < count; ++b) {
        const Transition& t = batch[b];
        require_vector(t.observation, input, "observation");
        require_vector(t.action, action, "action");
        require_vector(t.next_observation, input, "next_observation");

        z[b] = matvec(encoder_, latent, input, t.observation);
        u[b] = z[b];
        u[b].insert(u[b].end(), t.action.begin(), t.action.end());
        const std::vector<double> predicted = matvec(predictor_, latent, predictor_in, u[b]);
        /* 教師は勾配を流さない（EMA 重みで次の観測を写す） */
        const std::vector<double> target = matvec(target_, latent, input, t.next_observation);

        gp[b].assign(latent, 0.0);
        for (std::size_t d = 0; d < latent; ++d) {
            const double diff = predicted[d] - target[d];
            invariance += diff * diff;
            /* 不変性損失 = mean over (batch, dim) of diff^2 の勾配 */
            gp[b][d] = config_.invariance_weight * 2.0 * diff * inv_count * inv_dim;
        }
    }
    invariance *= inv_count * inv_dim;

    /* 次元ごとの平均・分散（1/B の母分散。分散正則化の式と揃える） */
    std::vector<double> mean(latent, 0.0);
    for (std::size_t b = 0; b < count; ++b) {
        for (std::size_t d = 0; d < latent; ++d) {
            mean[d] += z[b][d] * inv_count;
        }
    }
    std::vector<std::vector<double>> centered(count, std::vector<double>(latent, 0.0));
    std::vector<double> stddev(latent, 0.0);
    for (std::size_t b = 0; b < count; ++b) {
        for (std::size_t d = 0; d < latent; ++d) {
            centered[b][d] = z[b][d] - mean[d];
            stddev[d] += centered[b][d] * centered[b][d] * inv_count;
        }
    }
    double variance_loss = 0.0;
    for (std::size_t d = 0; d < latent; ++d) {
        stddev[d] = std::sqrt(stddev[d] + kVarianceEpsilon);
        variance_loss += std::max(0.0, config_.variance_target - stddev[d]) * inv_dim;
    }

    /* 共分散 C = Zc^T Zc / (B-1)。対角を除いた二乗和を損失とする */
    std::vector<std::vector<double>> cov(latent, std::vector<double>(latent, 0.0));
    for (std::size_t b = 0; b < count; ++b) {
        for (std::size_t i = 0; i < latent; ++i) {
            for (std::size_t j = 0; j < latent; ++j) {
                cov[i][j] += centered[b][i] * centered[b][j] / dof;
            }
        }
    }
    double covariance_loss = 0.0;
    std::vector<std::vector<double>> off(latent, std::vector<double>(latent, 0.0));
    for (std::size_t i = 0; i < latent; ++i) {
        for (std::size_t j = 0; j < latent; ++j) {
            if (i != j) {
                off[i][j] = cov[i][j];
                covariance_loss += cov[i][j] * cov[i][j] * inv_dim;
            }
        }
    }

    Gradients result;
    result.terms.invariance = invariance;
    result.terms.variance = variance_loss;
    result.terms.covariance = covariance_loss;
    result.terms.total = config_.invariance_weight * invariance +
                         config_.variance_weight * variance_loss +
                         config_.covariance_weight * covariance_loss;

    /* 潜在 z に届く勾配: 予測経路（V の潜在部分）と、分散・共分散の正則化の和 */
    std::vector<std::vector<double>> grad_z(count, std::vector<double>(latent, 0.0));
    result.predictor.assign(latent * predictor_in, 0.0);
    for (std::size_t b = 0; b < count; ++b) {
        for (std::size_t d = 0; d < latent; ++d) {
            for (std::size_t j = 0; j < predictor_in; ++j) {
                result.predictor[d * predictor_in + j] += gp[b][d] * u[b][j];
            }
        }
        for (std::size_t k = 0; k < latent; ++k) {
            double via_predictor = 0.0;
            for (std::size_t d = 0; d < latent; ++d) {
                via_predictor += predictor_[d * predictor_in + k] * gp[b][d];
            }
            grad_z[b][k] = via_predictor;
        }
    }
    for (std::size_t b = 0; b < count; ++b) {
        for (std::size_t d = 0; d < latent; ++d) {
            /* 分散項: 標準偏差が gamma を下回る次元だけ、(z - mean) / (B * std) の向きに押し上げる */
            if (stddev[d] < config_.variance_target) {
                grad_z[b][d] += config_.variance_weight * (-inv_dim) * centered[b][d] * inv_count / stddev[d];
            }
            /* 共分散項: d/dZc = 4 / (D (B-1)) * Zc M（M は対角を除いた共分散） */
            double cov_grad = 0.0;
            for (std::size_t j = 0; j < latent; ++j) {
                cov_grad += off[d][j] * centered[b][j];
            }
            grad_z[b][d] += config_.covariance_weight * 4.0 * inv_dim / dof * cov_grad;
        }
    }

    /* 勾配を W に伝える: dW = sum_b grad_z_b x_b^T */
    result.encoder.assign(latent * input, 0.0);
    for (std::size_t b = 0; b < count; ++b) {
        for (std::size_t k = 0; k < latent; ++k) {
            for (std::size_t i = 0; i < input; ++i) {
                result.encoder[k * input + i] += grad_z[b][k] * batch[b].observation[i];
            }
        }
    }
    return result;
}

LossTerms LatentJepa::loss(std::span<const Transition> batch) const {
    return compute_gradients(batch).terms;
}

LossTerms LatentJepa::train_step(std::span<const Transition> batch) {
    const Gradients gradients = compute_gradients(batch);
    for (std::size_t i = 0; i < encoder_.size(); ++i) {
        encoder_[i] -= config_.learning_rate * gradients.encoder[i];
    }
    for (std::size_t i = 0; i < predictor_.size(); ++i) {
        predictor_[i] -= config_.learning_rate * gradients.predictor[i];
    }
    /* 非有限の検出は更新の後になるため、throw 時には W/V が既に書き換わっている（部分的な更新）。呼び出し側は状態を捨てること。巻き戻しはしない */
    if (contains_non_finite(encoder_) || contains_non_finite(predictor_)) {
        throw std::runtime_error("更新後の重みが有限でなくなりました。learning_rate を下げてください");
    }
    /* EMA 教師は更新後のオンライン重みへ緩やかに追従する */
    const double momentum = config_.ema_momentum;
    for (std::size_t i = 0; i < target_.size(); ++i) {
        target_[i] = momentum * target_[i] + (1.0 - momentum) * encoder_[i];
    }
    return gradients.terms;
}

CollapseReport LatentJepa::collapse_report(std::span<const std::vector<double>> observations) const {
    if (observations.size() < 2) {
        throw std::invalid_argument("observations は2件以上である必要があります");
    }
    const std::size_t count = observations.size();
    const std::size_t latent = config_.latent_dim;
    const double inv_count = 1.0 / static_cast<double>(count);
    const double dof = static_cast<double>(count - 1);

    std::vector<std::vector<double>> z(count);
    for (std::size_t b = 0; b < count; ++b) {
        z[b] = encode(observations[b]);
    }
    std::vector<double> mean(latent, 0.0);
    for (const auto& row : z) {
        for (std::size_t d = 0; d < latent; ++d) {
            mean[d] += row[d] * inv_count;
        }
    }
    /* 報告用の共分散は不偏（1/(B-1)）で数える */
    std::vector<std::vector<double>> cov(latent, std::vector<double>(latent, 0.0));
    for (const auto& row : z) {
        for (std::size_t i = 0; i < latent; ++i) {
            for (std::size_t j = 0; j < latent; ++j) {
                cov[i][j] += (row[i] - mean[i]) * (row[j] - mean[j]) / dof;
            }
        }
    }
    CollapseReport report;
    report.min_std = std::sqrt(cov[0][0]);
    double std_sum = 0.0;
    for (std::size_t d = 0; d < latent; ++d) {
        const double sd = std::sqrt(cov[d][d]);
        std_sum += sd;
        report.min_std = std::min(report.min_std, sd);
    }
    report.mean_std = std_sum / static_cast<double>(latent);
    for (std::size_t i = 0; i < latent; ++i) {
        for (std::size_t j = i + 1; j < latent; ++j) {
            const double denom = std::sqrt(cov[i][i] * cov[j][j]);
            /* 標準偏差が0の次元は相関を定義できないので 0 とみなす */
            const double corr = denom > 0.0 ? cov[i][j] / denom : 0.0;
            report.max_abs_correlation = std::max(report.max_abs_correlation, std::fabs(corr));
        }
    }
    return report;
}

const std::vector<double>& LatentJepa::encoder_weights() const noexcept {
    return encoder_;
}

const std::vector<double>& LatentJepa::predictor_weights() const noexcept {
    return predictor_;
}

const std::vector<double>& LatentJepa::target_weights() const noexcept {
    return target_;
}

void LatentJepa::set_online_weights(std::span<const double> encoder, std::span<const double> predictor) {
    const std::size_t latent = config_.latent_dim;
    require_vector(encoder, latent * config_.input_dim, "encoder");
    require_vector(predictor, latent * (latent + config_.action_dim), "predictor");
    encoder_.assign(encoder.begin(), encoder.end());
    predictor_.assign(predictor.begin(), predictor.end());
}

}  // namespace kadoka::latent_jepa
