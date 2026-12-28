#include "kadoka/pure_cma_es/cma_es.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <numeric>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::pure_cma_es {
namespace {

// 固有値の下限。これより小さい固有値は退化として切り上げる。
constexpr double kMinEigenValue = 1e-12;
// Jacobi 法の掃引回数の上限。小さい次元では十分収束する。
constexpr int kMaxJacobiSweeps = 100;
// チェックポイントのヘッダ行の識別子。
constexpr std::string_view kCheckpointHeader = "KADOKA_PURE_CMA_ES";

// {
//   責務: [uniform01: 乱数から開区間(0,1)の一様乱数を作る],
//   処理: ["上位53ビットを使い、0と1を含まない値にする"],
//   引数: [rng: 乱数生成器（状態が進む）],
//   戻り値: [value: 0と1の間の値],
//   副作用: [乱数生成器の状態を1つ進める],
//   エラー: [なし]
// }
double uniform01(std::mt19937_64& rng) {
    constexpr double kScale = 1.0 / 9007199254740992.0; // 2^-53
    return (static_cast<double>(rng() >> 11) + 0.5) * kScale;
}

// {
//   責務: [standard_normal: 標準正規乱数を1つ作る],
//   処理: ["Box-Muller 法で2つの一様乱数から1つ作る（余りの値は保持しない）"],
//   引数: [rng: 乱数生成器（状態が進む）],
//   戻り値: [value: 平均0・分散1の乱数],
//   副作用: [乱数生成器の状態を2つ進める],
//   エラー: [なし]
// }
double standard_normal(std::mt19937_64& rng) {
    const double u1 = uniform01(rng);
    const double u2 = uniform01(rng);
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * 3.14159265358979323846 * u2);
}

// {
//   責務: [format_double: 実数を17桁の文字列にして、復元時に同じ値になるようにする],
//   処理: ["ロケールに依らない形式で書く"],
//   引数: [value: 書く実数],
//   戻り値: [text: 17桁の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_double(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17) << value;
    return out.str();
}

// {
//   責務: [parse_numbers: 空白区切りの実数列を、個数を確かめて読む],
//   処理: ["各値を実数として読む" "個数が合わない、または有限でない値があれば例外を送出する"],
//   引数: [text: 空白区切りの文字列] [expected: 期待する個数] [name: エラー表示用の項目名],
//   戻り値: [values: 読んだ実数列],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 個数が違う、または読めない・有限でない値がある]
// }
std::vector<double> parse_numbers(std::string_view text, std::size_t expected, const std::string& name) {
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    std::vector<double> values;
    double value = 0.0;
    while (in >> value) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("checkpoint " + name + " must be finite");
        }
        values.push_back(value);
    }
    // 途中で読めなくなった場合は、数値ではない文字が含まれている
    if (!in.eof()) {
        throw std::invalid_argument("checkpoint " + name + " has an invalid number");
    }
    if (values.size() != expected) {
        throw std::invalid_argument("checkpoint " + name + " has an unexpected count");
    }
    return values;
}

// {
//   責務: [jacobi_eigen: 対称行列の固有値と固有ベクトルを巡回Jacobi法で求める],
//   処理: [
//     "非対角成分の二乗和が十分小さくなるまで、非対角成分を1つずつ回転で0にする",
//     "回転を固有ベクトル行列にも掛けて、列を固有ベクトルにする"
//   ],
//   引数: [matrix: 対称な d×d 行列（行優先・書き換えられる）] [dimension: 次元 d] [values: 固有値の出力先] [vectors: 固有ベクトル行列（行優先、列が固有ベクトル）の出力先],
//   戻り値: [],
//   副作用: [matrix・values・vectors を書き換える],
//   エラー: [なし（掃引回数の上限に達しても、その時点の値を返す）]
// }
void jacobi_eigen(std::vector<double>& matrix, std::size_t dimension, std::vector<double>& values,
                  std::vector<double>& vectors) {
    const std::size_t d = dimension;
    auto at = [d](std::vector<double>& m, std::size_t r, std::size_t c) -> double& { return m[r * d + c]; };
    vectors.assign(d * d, 0.0);
    for (std::size_t i = 0; i < d; ++i) {
        vectors[i * d + i] = 1.0;
    }
    for (int sweep = 0; sweep < kMaxJacobiSweeps; ++sweep) {
        double off = 0.0;
        for (std::size_t p = 0; p < d; ++p) {
            for (std::size_t q = p + 1; q < d; ++q) {
                off += at(matrix, p, q) * at(matrix, p, q);
            }
        }
        // 非対角成分がほぼ0なら収束とみなす
        if (off < 1e-30) {
            break;
        }
        for (std::size_t p = 0; p < d; ++p) {
            for (std::size_t q = p + 1; q < d; ++q) {
                const double apq = at(matrix, p, q);
                if (std::fabs(apq) < 1e-300) {
                    continue;
                }
                // 回転角を求める（Numerical Recipes の Jacobi 法と同じ式）
                const double theta = (at(matrix, q, q) - at(matrix, p, p)) / (2.0 * apq);
                const double t = (theta >= 0.0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0);
                const double s = t * c;
                // 列 p, q に回転を掛ける
                for (std::size_t k = 0; k < d; ++k) {
                    const double akp = at(matrix, k, p);
                    const double akq = at(matrix, k, q);
                    at(matrix, k, p) = c * akp - s * akq;
                    at(matrix, k, q) = s * akp + c * akq;
                }
                // 行 p, q に回転を掛ける
                for (std::size_t k = 0; k < d; ++k) {
                    const double apk = at(matrix, p, k);
                    const double aqk = at(matrix, q, k);
                    at(matrix, p, k) = c * apk - s * aqk;
                    at(matrix, q, k) = s * apk + c * aqk;
                }
                // 固有ベクトル行列の列 p, q に回転を掛ける
                for (std::size_t k = 0; k < d; ++k) {
                    const double vkp = at(vectors, k, p);
                    const double vkq = at(vectors, k, q);
                    at(vectors, k, p) = c * vkp - s * vkq;
                    at(vectors, k, q) = s * vkp + c * vkq;
                }
            }
        }
    }
    values.resize(d);
    for (std::size_t i = 0; i < d; ++i) {
        values[i] = matrix[i * d + i];
    }
}

// {
//   責務: [identity_matrix: d×d の単位行列を行優先で作る],
//   処理: ["対角成分だけ1にする"],
//   引数: [dimension: 次元 d],
//   戻り値: [matrix: 行優先の単位行列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> identity_matrix(std::size_t dimension) {
    std::vector<double> matrix(dimension * dimension, 0.0);
    for (std::size_t i = 0; i < dimension; ++i) {
        matrix[i * dimension + i] = 1.0;
    }
    return matrix;
}

} // namespace

// {
//   責務: [CmaEsOptimizer: 設定から初期状態（平均・単位共分散・経路0）を作る],
//   処理: ["次元が1以上・初期平均が有限・step sizeが正の有限値かを確かめる" "単位共分散と0の経路を作り、乱数をseedで初期化する" "内部の定数と固有分解を計算する（委譲先の復元用コンストラクタ）"],
//   引数: [config: 初期平均・step size・seed],
//   戻り値: [optimizer: 作った最適化器],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 初期平均が空・非有限、またはstep sizeが0以下・非有限]
// }
CmaEsOptimizer::CmaEsOptimizer(const CmaEsConfig& config)
    : CmaEsOptimizer(config.initial_mean.size(), config.sigma, 0, config.initial_mean,
                     identity_matrix(config.initial_mean.size()), std::vector<double>(config.initial_mean.size(), 0.0),
                     std::vector<double>(config.initial_mean.size(), 0.0), std::mt19937_64(config.seed)) {}

// {
//   責務: [CmaEsOptimizer: 全状態を受け取り、定数と固有分解を計算して最適化器を作る],
//   処理: [
//     "次元・平均・共分散・経路・step sizeの個数と有限性を検証する",
//     "候補数 lambda = 4 + floor(3 ln d)、上位数 mu = floor(lambda / 2)、重み・mueff・学習率を求める",
//     "共分散行列の固有分解を計算する"
//   ],
//   引数: [dimension: 次元数] [sigma: step size] [generation: 世代数] [mean: 平均] [covariance: 共分散] [ps: step size 経路] [pc: 共分散経路] [rng: 乱数の状態],
//   戻り値: [optimizer: 作った最適化器],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 次元が0、または個数が合わない、またはstep sizeが0以下・非有限]
// }
CmaEsOptimizer::CmaEsOptimizer(std::size_t dimension, double sigma, std::uint64_t generation, std::vector<double> mean,
                               std::vector<double> covariance, std::vector<double> ps, std::vector<double> pc,
                               std::mt19937_64 rng)
    : dimension_(dimension), generation_(generation), sigma_(sigma), mean_(std::move(mean)),
      covariance_(std::move(covariance)), ps_(std::move(ps)), pc_(std::move(pc)), rng_(std::move(rng)) {
    if (dimension_ == 0) {
        throw std::invalid_argument("CMA-ES dimension must be at least 1");
    }
    if (mean_.size() != dimension_ || covariance_.size() != dimension_ * dimension_ || ps_.size() != dimension_ ||
        pc_.size() != dimension_) {
        throw std::invalid_argument("CMA-ES state sizes do not match the dimension");
    }
    if (!(sigma_ > 0.0) || !std::isfinite(sigma_)) {
        throw std::invalid_argument("CMA-ES sigma must be positive and finite");
    }
    for (const double value : mean_) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("CMA-ES mean must be finite");
        }
    }
    const double d = static_cast<double>(dimension_);
    // 候補数と上位数（標準の設定）
    lambda_ = static_cast<std::size_t>(4.0 + std::floor(3.0 * std::log(d)));
    mu_ = lambda_ / 2;
    // 上位候補の重み（対数の減衰）と有効個体数 mueff
    recombination_weights_.resize(mu_);
    double weight_sum = 0.0;
    for (std::size_t i = 0; i < mu_; ++i) {
        recombination_weights_[i] = std::log(static_cast<double>(mu_) + 0.5) - std::log(static_cast<double>(i) + 1.0);
        weight_sum += recombination_weights_[i];
    }
    double squared_sum = 0.0;
    for (double& weight : recombination_weights_) {
        weight /= weight_sum;
        squared_sum += weight * weight;
    }
    mueff_ = 1.0 / squared_sum;
    // 学習率と減衰（Hansen の標準式）
    cc_ = (4.0 + mueff_ / d) / (d + 4.0 + 2.0 * mueff_ / d);
    cs_ = (mueff_ + 2.0) / (d + mueff_ + 5.0);
    c1_ = 2.0 / ((d + 1.3) * (d + 1.3) + mueff_);
    cmu_ = std::min(1.0 - c1_, 2.0 * (mueff_ - 2.0 + 1.0 / mueff_) / ((d + 2.0) * (d + 2.0) + mueff_));
    cmu_ = std::max(cmu_, 0.0);
    damps_ = 1.0 + 2.0 * std::max(0.0, std::sqrt((mueff_ - 1.0) / (d + 1.0)) - 1.0) + cs_;
    chi_n_ = std::sqrt(d) * (1.0 - 1.0 / (4.0 * d) + 1.0 / (21.0 * d * d));
    recompute_eigen();
}

// {
//   責務: [ask: 現在の分布から lambda 個の候補を標本抽出する],
//   処理: [
//     "各候補について、d 個の標準正規乱数 z を作る",
//     "候補 x = m + sigma * B * (D * z) を作る（B・D は共分散の固有分解）"
//   ],
//   引数: [],
//   戻り値: [candidates: lambda 個の候補（各 d 次元）],
//   副作用: [乱数生成器の状態が進む],
//   エラー: [なし]
// }
std::vector<std::vector<double>> CmaEsOptimizer::ask() {
    std::vector<std::vector<double>> candidates(lambda_, std::vector<double>(dimension_, 0.0));
    std::vector<double> z(dimension_, 0.0);
    for (std::size_t k = 0; k < lambda_; ++k) {
        for (std::size_t j = 0; j < dimension_; ++j) {
            z[j] = std::sqrt(eigen_values_[j]) * standard_normal(rng_);
        }
        for (std::size_t i = 0; i < dimension_; ++i) {
            double y = 0.0;
            for (std::size_t j = 0; j < dimension_; ++j) {
                y += eigen_vectors_[i * dimension_ + j] * z[j];
            }
            candidates[k][i] = mean_[i] + sigma_ * y;
        }
    }
    return candidates;
}

// {
//   責務: [tell: 候補とその評価値から分布を1世代分更新する],
//   処理: [
//     "評価値の高い順に候補を並べ、上位 mu 個の重み付き平均 yw を求める",
//     "平均を更新する（m' = m + sigma * yw）",
//     "step size 経路 ps を C^(-1/2) yw で更新する",
//     "共分散経路 pc を更新する（hsig で停止条件を判定する）",
//     "共分散行列 C を更新して固有分解し直す",
//     "step size を更新し、世代数を1つ増やす"
//   ],
//   引数: [candidates: ask が返した lambda 個の候補] [fitness: 候補ごとの評価値（大きいほど良い）],
//   戻り値: [],
//   副作用: [平均・共分散・step size・経路・世代・固有分解を更新する],
//   エラー: [std::invalid_argument: 候補数・次元・評価値の個数が合わない、または評価値が有限でない]
// }
void CmaEsOptimizer::tell(const std::vector<std::vector<double>>& candidates, const std::vector<double>& fitness) {
    if (candidates.size() != lambda_ || fitness.size() != lambda_) {
        throw std::invalid_argument("CMA-ES tell requires lambda candidates and fitness values");
    }
    for (std::size_t k = 0; k < lambda_; ++k) {
        if (candidates[k].size() != dimension_) {
            throw std::invalid_argument("CMA-ES candidate dimension does not match");
        }
        if (!std::isfinite(fitness[k])) {
            throw std::invalid_argument("CMA-ES fitness must be finite");
        }
    }
    const double d = static_cast<double>(dimension_);
    // 評価値の高い順（同点は番号の小さい方）に並べる
    std::vector<std::size_t> order(lambda_);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&fitness](std::size_t a, std::size_t b) { return fitness[a] > fitness[b]; });
    // 上位 mu 個の正規化した変位 y_k = (x_k - m) / sigma と、その重み付き平均 yw
    std::vector<std::vector<double>> y(mu_, std::vector<double>(dimension_, 0.0));
    std::vector<double> yw(dimension_, 0.0);
    for (std::size_t k = 0; k < mu_; ++k) {
        const std::vector<double>& x = candidates[order[k]];
        for (std::size_t i = 0; i < dimension_; ++i) {
            y[k][i] = (x[i] - mean_[i]) / sigma_;
            yw[i] += recombination_weights_[k] * y[k][i];
        }
    }
    // 平均の更新（cm = 1）
    std::vector<double> new_mean(dimension_, 0.0);
    for (std::size_t i = 0; i < dimension_; ++i) {
        new_mean[i] = mean_[i] + sigma_ * yw[i];
    }
    // C^(-1/2) yw = B D^(-1) B^T yw を求める
    std::vector<double> rotated(dimension_, 0.0);
    for (std::size_t j = 0; j < dimension_; ++j) {
        double component = 0.0;
        for (std::size_t i = 0; i < dimension_; ++i) {
            component += eigen_vectors_[i * dimension_ + j] * yw[i];
        }
        rotated[j] = component / std::sqrt(eigen_values_[j]);
    }
    std::vector<double> inv_sqrt_yw(dimension_, 0.0);
    for (std::size_t i = 0; i < dimension_; ++i) {
        for (std::size_t j = 0; j < dimension_; ++j) {
            inv_sqrt_yw[i] += eigen_vectors_[i * dimension_ + j] * rotated[j];
        }
    }
    // step size 経路の更新
    const double ps_factor = std::sqrt(cs_ * (2.0 - cs_) * mueff_);
    double ps_norm_sq = 0.0;
    for (std::size_t i = 0; i < dimension_; ++i) {
        ps_[i] = (1.0 - cs_) * ps_[i] + ps_factor * inv_sqrt_yw[i];
        ps_norm_sq += ps_[i] * ps_[i];
    }
    // 世代数は更新後の値で数える（hsig の補正に使う）
    const std::uint64_t t = generation_ + 1;
    const double ps_norm = std::sqrt(ps_norm_sq);
    const double correction = std::sqrt(1.0 - std::pow(1.0 - cs_, 2.0 * static_cast<double>(t)));
    const bool hsig = (ps_norm / correction / chi_n_) < (1.4 + 2.0 / (d + 1.0));
    // 共分散経路の更新
    const double pc_factor = std::sqrt(cc_ * (2.0 - cc_) * mueff_);
    for (std::size_t i = 0; i < dimension_; ++i) {
        pc_[i] = (1.0 - cc_) * pc_[i] + (hsig ? pc_factor * yw[i] : 0.0);
    }
    // 共分散行列の更新
    // hsig が偽のときは pc の寄与を少し弱める（標準式の (1 - hsig) 項）
    const double rank_one_fade = (1.0 - (hsig ? 1.0 : 0.0)) * cc_ * (2.0 - cc_);
    std::vector<double> next_covariance(dimension_ * dimension_, 0.0);
    for (std::size_t i = 0; i < dimension_; ++i) {
        for (std::size_t j = 0; j < dimension_; ++j) {
            double value = (1.0 - c1_ - cmu_) * covariance_[i * dimension_ + j];
            value += c1_ * (pc_[i] * pc_[j] + rank_one_fade * covariance_[i * dimension_ + j]);
            for (std::size_t k = 0; k < mu_; ++k) {
                value += cmu_ * recombination_weights_[k] * y[k][i] * y[k][j];
            }
            next_covariance[i * dimension_ + j] = value;
        }
    }
    // step size の更新
    const double next_sigma = sigma_ * std::exp((cs_ / damps_) * (ps_norm / chi_n_ - 1.0));
    mean_ = std::move(new_mean);
    covariance_ = std::move(next_covariance);
    sigma_ = next_sigma;
    generation_ = t;
    recompute_eigen();
}

// {
//   責務: [dimension: 次元数 d を返す],
//   処理: ["保持している次元数を返す"],
//   引数: [],
//   戻り値: [dimension: 特徴重みの個数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t CmaEsOptimizer::dimension() const noexcept {
    return dimension_;
}

// {
//   責務: [lambda: 世代あたりの候補数を返す],
//   処理: ["保持している候補数を返す"],
//   引数: [],
//   戻り値: [lambda: 4 + floor(3 ln d)],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t CmaEsOptimizer::lambda() const noexcept {
    return lambda_;
}

// {
//   責務: [mu: 更新に使う上位候補数を返す],
//   処理: ["保持している上位数を返す"],
//   引数: [],
//   戻り値: [mu: floor(lambda / 2)],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t CmaEsOptimizer::mu() const noexcept {
    return mu_;
}

// {
//   責務: [generation: 完了した世代数を返す],
//   処理: ["保持している世代数を返す"],
//   引数: [],
//   戻り値: [generation: tell の成功回数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t CmaEsOptimizer::generation() const noexcept {
    return generation_;
}

// {
//   責務: [sigma: 現在の step size を返す],
//   処理: ["保持している step size を返す"],
//   引数: [],
//   戻り値: [sigma: step size],
//   副作用: [なし],
//   エラー: [なし]
// }
double CmaEsOptimizer::sigma() const noexcept {
    return sigma_;
}

// {
//   責務: [mean: 現在の平均を参照で返す],
//   処理: ["保持している平均の参照を返す"],
//   引数: [],
//   戻り値: [mean: d 次元の平均],
//   副作用: [なし],
//   エラー: [なし]
// }
const std::vector<double>& CmaEsOptimizer::mean() const noexcept {
    return mean_;
}

// {
//   責務: [covariance: 現在の共分散行列を参照で返す],
//   処理: ["保持している共分散行列の参照を返す"],
//   引数: [],
//   戻り値: [covariance: 行優先の d×d 行列],
//   副作用: [なし],
//   エラー: [なし]
// }
const std::vector<double>& CmaEsOptimizer::covariance() const noexcept {
    return covariance_;
}

// {
//   責務: [serialize: 平均・共分散・step size・経路・乱数・世代をバージョン付きテキストにする],
//   処理: ["ヘッダ行を書く" "次元・世代・step size・平均・共分散・経路を1行ずつ書く（実数は17桁）" "乱数の状態を書く"],
//   引数: [],
//   戻り値: [text: チェックポイントの本文],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string CmaEsOptimizer::serialize() const {
    auto join = [](const std::vector<double>& values) {
        std::string out;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i > 0) {
                out += ' ';
            }
            out += format_double(values[i]);
        }
        return out;
    };
    std::ostringstream rng_text;
    rng_text.imbue(std::locale::classic());
    rng_text << rng_;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kCheckpointHeader << '\t' << kCheckpointSchemaVersion << '\n';
    out << "dimension\t" << dimension_ << '\n';
    out << "generation\t" << generation_ << '\n';
    out << "sigma\t" << format_double(sigma_) << '\n';
    out << "mean\t" << join(mean_) << '\n';
    out << "covariance\t" << join(covariance_) << '\n';
    out << "ps\t" << join(ps_) << '\n';
    out << "pc\t" << join(pc_) << '\n';
    out << "rng\t" << rng_text.str() << '\n';
    return out.str();
}

// {
//   責務: [deserialize: serialize の本文から最適化器の状態を復元する],
//   処理: [
//     "ヘッダとバージョンを確かめる",
//     "各項目を順に読み、次元・個数・有限性を検証する",
//     "乱数の状態を復元し、固有分解を計算し直す（保存時と同じ結果になる）"
//   ],
//   引数: [text: serialize が返した本文],
//   戻り値: [optimizer: 復元した最適化器],
//   副作用: [なし],
//   エラー: [std::invalid_argument: ヘッダ・バージョン・項目の順・数値・次元が不正]
// }
CmaEsOptimizer CmaEsOptimizer::deserialize(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string line;
    std::vector<std::pair<std::string, std::string>> fields;
    while (std::getline(in, line)) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) {
            throw std::invalid_argument("checkpoint line has no tab");
        }
        fields.emplace_back(line.substr(0, tab), line.substr(tab + 1));
    }
    const std::vector<std::string> keys = {"dimension", "generation", "sigma", "mean", "covariance", "ps", "pc", "rng"};
    if (fields.size() != keys.size() + 1) {
        throw std::invalid_argument("checkpoint has an unexpected number of lines");
    }
    // ヘッダ行の識別子とバージョンを確かめる
    const std::string expected_header = std::string(kCheckpointHeader);
    if (fields[0].first != expected_header || fields[0].second != std::to_string(kCheckpointSchemaVersion)) {
        throw std::invalid_argument("checkpoint header or schema version does not match");
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (fields[i + 1].first != keys[i]) {
            throw std::invalid_argument("checkpoint field order does not match: " + keys[i]);
        }
    }
    // 次元を読み、以降の配列の個数を検証する
    std::istringstream dim_in(fields[1].second);
    std::size_t dimension = 0;
    if (!(dim_in >> dimension) || dimension == 0) {
        throw std::invalid_argument("checkpoint dimension is invalid");
    }
    std::istringstream gen_in(fields[2].second);
    std::uint64_t generation = 0;
    if (!(gen_in >> generation)) {
        throw std::invalid_argument("checkpoint generation is invalid");
    }
    const std::vector<double> sigma = parse_numbers(fields[3].second, 1, "sigma");
    std::vector<double> mean = parse_numbers(fields[4].second, dimension, "mean");
    std::vector<double> covariance = parse_numbers(fields[5].second, dimension * dimension, "covariance");
    std::vector<double> ps = parse_numbers(fields[6].second, dimension, "ps");
    std::vector<double> pc = parse_numbers(fields[7].second, dimension, "pc");
    std::mt19937_64 rng;
    std::istringstream rng_in(fields[8].second);
    rng_in.imbue(std::locale::classic());
    if (!(rng_in >> rng)) {
        throw std::invalid_argument("checkpoint rng state is invalid");
    }
    return CmaEsOptimizer(dimension, sigma[0], generation, std::move(mean), std::move(covariance), std::move(ps),
                          std::move(pc), rng);
}

// {
//   責務: [recompute_eigen: 共分散行列の固有分解を計算し直し、対称化する],
//   処理: [
//     "共分散行列を対称化する（(C + C^T) / 2）",
//     "Jacobi 法で固有値・固有ベクトルを求める",
//     "固有値を1e-12未満なら1e-12に切り上げる"
//   ],
//   引数: [],
//   戻り値: [],
//   副作用: [eigen_values_・eigen_vectors_・covariance_（対称化）を書き換える],
//   エラー: [なし]
// }
void CmaEsOptimizer::recompute_eigen() {
    const std::size_t d = dimension_;
    for (std::size_t i = 0; i < d; ++i) {
        for (std::size_t j = i + 1; j < d; ++j) {
            const double symmetric = 0.5 * (covariance_[i * d + j] + covariance_[j * d + i]);
            covariance_[i * d + j] = symmetric;
            covariance_[j * d + i] = symmetric;
        }
    }
    std::vector<double> work = covariance_;
    jacobi_eigen(work, d, eigen_values_, eigen_vectors_);
    for (double& value : eigen_values_) {
        value = std::max(value, kMinEigenValue);
    }
}

} // namespace kadoka::pure_cma_es
