#include "kadoka/minimax_regret/regret_predictor.hpp"

#include "kadoka/minimax_regret/linear_solver.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::minimax_regret {
namespace {

/* {
  "責務": {
    "require_finite_value": "値が有限であることを確かめる"
  },
  "処理": [
    "有限性を検証する"
  ],
  "引数": {
    "value": "検査する値",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "非有限ならinvalid_argument"
  ]
} */
void require_finite_value(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

} // namespace

std::vector<double> regret_features(const RegretMatrix& matrix, const std::size_t candidate,
                                    const std::size_t scenario) {
    // 場合の添字を先に確かめ、後知恵最善と評価値を求める。
    const auto best = hindsight_best(matrix, scenario);
    const auto value = matrix.value(candidate, scenario);
    // 欠損（または欠損を含む列の未定の後知恵最善）を特徴として使うと、偏った値になるため拒否する。
    if (!best.has_value() || !value.has_value())
        throw std::invalid_argument("missing value or undefined hindsight best cannot be used as a regret feature");
    return {*value, *best, matrix.scenarios()[scenario].probability};
}

RegretPredictor::RegretPredictor(const double ridge_penalty) : ridge_penalty_(ridge_penalty) {
    if (!std::isfinite(ridge_penalty) || ridge_penalty < 0.0)
        throw std::invalid_argument("ridge penalty must be finite and not negative");
}

void RegretPredictor::fit(std::span<const RegretSample> samples) {
    if (samples.empty())
        throw std::invalid_argument("training samples must not be empty");
    const std::size_t features = samples.front().features.size();
    if (features == 0)
        throw std::invalid_argument("feature count must be positive");

    // 件数と特徴の数が揃い、値が有限であることを確かめる。
    for (const RegretSample& sample : samples) {
        if (sample.features.size() != features)
            throw std::invalid_argument("all samples must have the same feature count");
        for (const double value : sample.features)
            require_finite_value(value, "feature must be finite");
        require_finite_value(sample.realized_regret, "realized regret must be finite");
    }

    // 先頭に定数項 1 を置いた正規方程式 (X^T X + 罰則) w = X^T y を組む。切片の列は罰則の対象外。
    const std::size_t dim = features + 1;
    std::vector<std::vector<double>> augmented(dim, std::vector<double>(dim + 1, 0.0));
    for (const RegretSample& sample : samples) {
        std::vector<double> x(dim, 1.0);
        for (std::size_t i = 0; i < features; ++i)
            x[i + 1] = sample.features[i];
        for (std::size_t i = 0; i < dim; ++i) {
            for (std::size_t j = 0; j < dim; ++j)
                augmented[i][j] += x[i] * x[j];
            augmented[i][dim] += x[i] * sample.realized_regret;
        }
    }
    for (std::size_t i = 1; i < dim; ++i)
        augmented[i][i] += ridge_penalty_;

    weights_ = solve_linear_system(augmented);
    feature_count_ = features;
}

double RegretPredictor::predict(std::span<const double> features) const {
    if (weights_.empty())
        throw std::logic_error("regret predictor must be fitted before predict");
    if (features.size() != feature_count_)
        throw std::invalid_argument("feature count does not match the training data");
    double predicted = weights_[0];
    for (std::size_t i = 0; i < features.size(); ++i) {
        require_finite_value(features[i], "feature must be finite");
        predicted += weights_[i + 1] * features[i];
    }
    return predicted;
}

bool RegretPredictor::fitted() const noexcept {
    return !weights_.empty();
}

std::size_t RegretPredictor::feature_count() const noexcept {
    return feature_count_;
}

const std::vector<double>& RegretPredictor::weights() const noexcept {
    return weights_;
}

} // namespace kadoka::minimax_regret
