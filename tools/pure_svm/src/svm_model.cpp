#include "kadoka/svm/svm_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::svm {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを確かめる" },
  "引数": { "value": "確かめる値", "what": "エラー文に入れる名前" },
  "エラー": { "std::invalid_argument": "値が NaN または無限大のとき" }
}
*/
void require_finite(double value, const char* what) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(what) + " must be finite");
    }
}

/*
{
  "責務": { "dot": "2 つの同じ次元のベクトルの内積を返す" },
  "引数": { "lhs": "一方のベクトル", "rhs": "もう一方のベクトル。次元は lhs と同じこと" },
  "戻り値": { "value": "内積" }
}
*/
double dot(const std::vector<double>& lhs, const std::vector<double>& rhs) {
    double sum = 0.0;
    for (std::size_t k = 0; k < lhs.size(); ++k) {
        sum += lhs[k] * rhs[k];
    }
    return sum;
}

/*
{
  "責務": { "squared_distance": "2 つの同じ次元のベクトルの二乗距離を返す" },
  "引数": { "lhs": "一方のベクトル", "rhs": "もう一方のベクトル。次元は lhs と同じこと" },
  "戻り値": { "value": "二乗距離" }
}
*/
double squared_distance(const std::vector<double>& lhs, const std::vector<double>& rhs) {
    double sum = 0.0;
    for (std::size_t k = 0; k < lhs.size(); ++k) {
        const double diff = lhs[k] - rhs[k];
        sum += diff * diff;
    }
    return sum;
}

/*
{
  "責務": { "soft_threshold": "ε 不感帯の縮小作用素。0 を中心に幅 threshold だけ縮める" },
  "引数": { "value": "縮める値", "threshold": "縮める幅。0 以上" },
  "戻り値": { "shrunk": "sign(value) * max(|value| - threshold, 0)" }
}
*/
double soft_threshold(double value, double threshold) {
    if (value > threshold) {
        return value - threshold;
    }
    if (value < -threshold) {
        return value + threshold;
    }
    return 0.0;
}

/*
{
  "責務": { "splitmix64": "64 bit 整数を混ぜて一様に近い値へ写す。分割の決定に使う" },
  "引数": { "value": "混ぜる値" },
  "戻り値": { "mixed": "混ぜた後の 64 bit 整数" }
}
*/
std::uint64_t splitmix64(std::uint64_t value) {
    std::uint64_t z = value + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "shuffled_order": "0 から n-1 の列を seed から決まる順に並べる" },
  "処理": ["Fisher-Yates 法で後ろから交換する。乱数は mt19937_64 の生の出力だけを使う"],
  "引数": { "count": "要素数", "seed": "乱数の種" },
  "戻り値": { "order": "並べ替えた添字の列" }
}
*/
std::vector<std::size_t> shuffled_order(std::size_t count, std::uint64_t seed) {
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::mt19937_64 engine(seed);
    for (std::size_t i = count; i > 1; --i) {
        const std::size_t j = static_cast<std::size_t>(engine() % i);
        std::swap(order[i - 1], order[j]);
    }
    return order;
}

/*
{
  "責務": { "validate_rows": "学習行と目的値の形と値を確かめる" },
  "引数": { "rows": "特徴量の行", "targets": "目的値" },
  "戻り値": { "dimension": "行の次元" },
  "エラー": { "std::invalid_argument": "行が空、次元が不揃い、行数と目的値が不一致、または値が有限でないとき" }
}
*/
std::size_t validate_rows(const std::vector<std::vector<double>>& rows, const std::vector<double>& targets) {
    if (rows.empty()) {
        throw std::invalid_argument("svm rows must not be empty");
    }
    if (rows.size() != targets.size()) {
        throw std::invalid_argument("svm rows and targets must have the same size");
    }
    const std::size_t dimension = rows.front().size();
    if (dimension == 0) {
        throw std::invalid_argument("svm feature dimension must be positive");
    }
    for (const std::vector<double>& row : rows) {
        if (row.size() != dimension) {
            throw std::invalid_argument("svm rows must have the same dimension");
        }
        for (double value : row) {
            require_finite(value, "svm feature");
        }
    }
    for (double target : targets) {
        require_finite(target, "svm target");
    }
    return dimension;
}

} // namespace

/*
{
  "責務": { "fit": "学習行から列ごとの平均と尺度を求める" },
  "処理": [
    "列ごとに平均を求め、その平均からの二乗和で母標準偏差を求める",
    "標準偏差が 1e-12 以下の列は尺度を 1 にする（仮の値（#479））。定数列は標準化後に 0 になる"
  ],
  "引数": { "rows": "学習行。各行の次元は同じで、空でないこと" },
  "副作用": { "状態": "mean_ と scale_ を置き換える" },
  "エラー": { "std::invalid_argument": "行が空、次元が揃わない、または値が有限でないとき" }
}
*/
void FeatureStandardizer::fit(const std::vector<std::vector<double>>& rows) {
    if (rows.empty()) {
        throw std::invalid_argument("standardizer rows must not be empty");
    }
    const std::size_t dimension = rows.front().size();
    if (dimension == 0) {
        throw std::invalid_argument("standardizer dimension must be positive");
    }
    for (const std::vector<double>& row : rows) {
        if (row.size() != dimension) {
            throw std::invalid_argument("standardizer rows must have the same dimension");
        }
        for (double value : row) {
            require_finite(value, "standardizer feature");
        }
    }
    const double count = static_cast<double>(rows.size());
    std::vector<double> mean(dimension, 0.0);
    for (const std::vector<double>& row : rows) {
        for (std::size_t k = 0; k < dimension; ++k) {
            mean[k] += row[k];
        }
    }
    for (double& value : mean) {
        value /= count;
    }
    std::vector<double> variance(dimension, 0.0);
    for (const std::vector<double>& row : rows) {
        for (std::size_t k = 0; k < dimension; ++k) {
            const double diff = row[k] - mean[k];
            variance[k] += diff * diff;
        }
    }
    std::vector<double> scale(dimension, 1.0);
    for (std::size_t k = 0; k < dimension; ++k) {
        const double deviation = std::sqrt(variance[k] / count);
        if (deviation > 1e-12) { // 仮の値（#479）: 定数列とみなす標準偏差の閾値
            scale[k] = deviation;
        }
    }
    mean_ = std::move(mean);
    scale_ = std::move(scale);
}

/*
{
  "責務": { "transform": "保存した平均と尺度で入力を標準化する" },
  "引数": { "raw": "標準化前の特徴量" },
  "戻り値": { "standardized": "標準化後の特徴量" },
  "エラー": { "std::invalid_argument": "次元が fit の次元と一致しないとき" }
}
*/
std::vector<double> FeatureStandardizer::transform(const std::vector<double>& raw) const {
    if (raw.size() != mean_.size()) {
        throw std::invalid_argument("standardizer input dimension does not match");
    }
    std::vector<double> standardized(raw.size());
    for (std::size_t k = 0; k < raw.size(); ++k) {
        standardized[k] = (raw[k] - mean_[k]) / scale_[k];
    }
    return standardized;
}

/*
{
  "責務": { "dimension": "fit 済みの特徴次元を返す" },
  "戻り値": { "dimension": "列数。未 fit なら 0" }
}
*/
std::size_t FeatureStandardizer::dimension() const noexcept {
    return mean_.size();
}

/*
{
  "責務": { "mean": "列ごとの平均を返す" },
  "戻り値": { "mean": "平均のベクトル" }
}
*/
const std::vector<double>& FeatureStandardizer::mean() const noexcept {
    return mean_;
}

/*
{
  "責務": { "scale": "列ごとの尺度を返す" },
  "戻り値": { "scale": "尺度のベクトル。定数列では 1" }
}
*/
const std::vector<double>& FeatureStandardizer::scale() const noexcept {
    return scale_;
}

/*
{
  "責務": { "predict": "生の特徴量から評価値を推論する" },
  "処理": [
    "標準化器で入力を写す",
    "線形核は bias と重みの内積を返す",
    "RBF 核は bias と各 support vector の係数付き RBF 値の和を返す"
  ],
  "引数": { "raw_features": "標準化前の特徴量。次元は fit 時と同じこと" },
  "戻り値": { "value": "評価値。学習時の目的値と同じ単位" },
  "エラー": { "std::invalid_argument": "次元が標準化器や重みと合わないとき" },
  "副作用": { "状態": "なし" }
}
*/
double SvmModel::predict(const std::vector<double>& raw_features) const {
    const std::vector<double> z = standardizer.transform(raw_features);
    if (kernel == KernelKind::Linear) {
        if (weights.size() != z.size()) {
            throw std::invalid_argument("linear svm weights do not match the feature dimension");
        }
        return bias + dot(weights, z);
    }
    double value = bias;
    for (std::size_t j = 0; j < support_vectors.size(); ++j) {
        value += dual_coefs[j] * std::exp(-gamma * squared_distance(z, support_vectors[j]));
    }
    return value;
}

/*
{
  "責務": { "inference_terms": "1 回の推論で行う乗算の概数を返す。推論コストの指標" },
  "戻り値": { "terms": "線形は次元数、RBF は support vector 数 × 次元数" }
}
*/
std::size_t SvmModel::inference_terms() const noexcept {
    if (kernel == KernelKind::Linear) {
        return standardizer.dimension();
    }
    return support_vectors.size() * standardizer.dimension();
}

/*
{
  "責務": { "train_svr": "学習行だけで標準化器を fit し、双対座標降下で SVR を学習する" },
  "処理": [
    "行数と設定の値を確かめ、行数が max_train_rows を超えたらエラーにする",
    "標準化器を学習行だけで fit し、全行を標準化する",
    "目的値の平均を bias とし、残りを学習の目的値にする",
    "行の処理順は seed から決め、各走査で同じ順に回す",
    "各行で ε 不感帯付きの 1 変数問題を解き、双対係数を [-C, C] に収める",
    "線形は重みを保持し、RBF は Gram 行列を作って行列の列を更新する",
    "全走査の最大変化が tolerance 以下か max_sweeps 到達で止める",
    "RBF の support vector 数が上限を超えたらエラーにする"
  ],
  "引数": {
    "rows": "特徴量の行。標準化器はこの行だけで fit する",
    "targets": "各行の目的値。有限であること",
    "preset": "学習設定",
    "report": "経過を書き込む先。空でもよい"
  },
  "戻り値": { "model": "学習済みモデル" },
  "副作用": { "状態": "report が空でなければ経過を書き込む" },
  "エラー": {
    "std::invalid_argument": "行や目的値が空・不一致・非有限、C や ε や tolerance が不正、行数が max_train_rows を超えるとき",
    "std::runtime_error": "RBF の support vector 数が max_support_vectors を超えたとき"
  },
  "補足": [
    "線形の計算量は 行数 × 次元数 × 走査回数。RBF は行数の二乗の Gram 行列を加える",
    "定数列の重みは 0 のまま残る。定数だけの学習でも NaN を出さない",
    "学習データの自己生成・外部棋譜の取り込みは本関数の外で行う（#473、#205）"
  ]
}
*/
SvmModel train_svr(const std::vector<std::vector<double>>& rows, const std::vector<double>& targets,
                   const SvmPreset& preset, SvmTrainingReport* report) {
    const std::size_t dimension = validate_rows(rows, targets);
    if (rows.size() > preset.max_train_rows) {
        throw std::invalid_argument("svm training rows exceed max_train_rows");
    }
    require_finite(preset.c, "svm C");
    require_finite(preset.epsilon, "svm epsilon");
    require_finite(preset.tolerance, "svm tolerance");
    if (preset.c <= 0.0 || preset.epsilon < 0.0 || preset.tolerance < 0.0 || preset.max_sweeps == 0) {
        throw std::invalid_argument("svm preset values are out of range");
    }
    if (preset.kernel == KernelKind::Rbf) {
        require_finite(preset.gamma, "svm gamma");
        if (preset.gamma <= 0.0) {
            throw std::invalid_argument("svm gamma must be positive");
        }
    }

    SvmModel model;
    model.kernel = preset.kernel;
    model.preset = preset;
    model.feature_schema = "pure_svm_board_v1";
    model.standardizer.fit(rows);
    model.gamma = preset.gamma;

    const std::size_t n = rows.size();
    std::vector<std::vector<double>> z;
    z.reserve(n);
    for (const std::vector<double>& row : rows) {
        z.push_back(model.standardizer.transform(row));
    }

    const double bias = std::accumulate(targets.begin(), targets.end(), 0.0) / static_cast<double>(n);
    model.bias = bias;
    std::vector<double> y(n);
    for (std::size_t i = 0; i < n; ++i) {
        y[i] = targets[i] - bias;
    }

    const std::vector<std::size_t> order = shuffled_order(n, preset.seed);
    std::vector<double> beta(n, 0.0);
    std::uint32_t sweeps = 0;
    bool converged = false;

    if (preset.kernel == KernelKind::Linear) {
        std::vector<double> w(dimension, 0.0);
        while (sweeps < preset.max_sweeps && !converged) {
            ++sweeps;
            double max_change = 0.0;
            for (std::size_t i : order) {
                const double a = dot(z[i], z[i]);
                if (a <= 0.0) {
                    continue;
                }
                const double gradient = dot(w, z[i]) - y[i];
                const double candidate = soft_threshold(beta[i] - gradient / a, preset.epsilon / a);
                const double updated = std::clamp(candidate, -preset.c, preset.c);
                const double delta = updated - beta[i];
                if (delta != 0.0) {
                    beta[i] = updated;
                    for (std::size_t k = 0; k < dimension; ++k) {
                        w[k] += delta * z[i][k];
                    }
                    max_change = std::max(max_change, std::fabs(delta));
                }
            }
            converged = max_change <= preset.tolerance;
        }
        model.weights = std::move(w);
    } else {
        std::vector<double> gram(n * n, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i; j < n; ++j) {
                const double value = std::exp(-preset.gamma * squared_distance(z[i], z[j]));
                gram[i * n + j] = value;
                gram[j * n + i] = value;
            }
        }
        std::vector<double> u(n, 0.0);
        while (sweeps < preset.max_sweeps && !converged) {
            ++sweeps;
            double max_change = 0.0;
            for (std::size_t i : order) {
                const double a = gram[i * n + i];
                if (a <= 0.0) {
                    continue;
                }
                const double gradient = u[i] - y[i];
                const double candidate = soft_threshold(beta[i] - gradient / a, preset.epsilon / a);
                const double updated = std::clamp(candidate, -preset.c, preset.c);
                const double delta = updated - beta[i];
                if (delta != 0.0) {
                    beta[i] = updated;
                    for (std::size_t j = 0; j < n; ++j) {
                        u[j] += delta * gram[i * n + j];
                    }
                    max_change = std::max(max_change, std::fabs(delta));
                }
            }
            converged = max_change <= preset.tolerance;
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (beta[i] != 0.0) {
                model.support_vectors.push_back(z[i]);
                model.dual_coefs.push_back(beta[i]);
            }
        }
        if (model.support_vectors.size() > preset.max_support_vectors) {
            throw std::runtime_error("svm support vectors exceed max_support_vectors");
        }
    }

    if (report != nullptr) {
        report->sweeps = sweeps;
        report->converged = converged;
        report->train_rows = n;
        report->support_count = static_cast<std::size_t>(
            std::count_if(beta.begin(), beta.end(), [](double value) { return value != 0.0; }));
    }
    return model;
}

/*
{
  "責務": { "mean_squared_error": "モデルの予測と目的値の平均二乗誤差を返す。heldout の予測誤差の指標" },
  "引数": {
    "model": "評価するモデル",
    "rows": "特徴量の行",
    "targets": "目的値"
  },
  "戻り値": { "error": "平均二乗誤差" },
  "エラー": { "std::invalid_argument": "行が空、または行数と目的値の数が一致しないとき" }
}
*/
double mean_squared_error(const SvmModel& model, const std::vector<std::vector<double>>& rows,
                          const std::vector<double>& targets) {
    if (rows.empty() || rows.size() != targets.size()) {
        throw std::invalid_argument("mean_squared_error needs non-empty rows matching targets");
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const double diff = model.predict(rows[i]) - targets[i];
        sum += diff * diff;
    }
    return sum / static_cast<double>(rows.size());
}

/*
{
  "責務": { "split_heldout_by_game": "対局 ID ごとに heldout かどうかを決め、同じ対局の行を train と heldout に分けない" },
  "処理": [
    "対局 ID と seed を splitmix64 で混ぜ、1000 で割った余りが heldout_permille 未満なら heldout とする",
    "同じ対局 ID なら常に同じ判定になる"
  ],
  "引数": {
    "game_ids": "各行が属する対局 ID",
    "heldout_permille": "heldout に割り当てる千分率。0 から 1000 まで",
    "seed": "分割の種"
  },
  "戻り値": { "is_heldout": "各行が heldout なら true" },
  "エラー": { "std::invalid_argument": "heldout_permille が 1000 を超えるとき" }
}
*/
std::vector<bool> split_heldout_by_game(const std::vector<std::uint64_t>& game_ids, std::uint32_t heldout_permille,
                                        std::uint64_t seed) {
    if (heldout_permille > 1000) {
        throw std::invalid_argument("heldout_permille must not exceed 1000");
    }
    const std::uint64_t salt = splitmix64(seed);
    std::vector<bool> is_heldout;
    is_heldout.reserve(game_ids.size());
    for (std::uint64_t game_id : game_ids) {
        const std::uint64_t bucket = splitmix64(game_id + salt) % 1000;
        is_heldout.push_back(bucket < heldout_permille);
    }
    return is_heldout;
}

} // namespace kadoka::shogi::svm
