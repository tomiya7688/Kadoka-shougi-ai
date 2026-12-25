#include "kadoka/representation_probe/linear_probe.hpp"

#include "kadoka/minimax_regret/linear_solver.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::representation_probe {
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
    "非有限なら invalid_argument"
  ]
} */
void require_finite_value(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": {
    "predict_value": "切片と重みの内積で1件の予測値を求める"
  },
  "処理": [
    "切片を足し、特徴と重みの積を加える"
  ],
  "引数": {
    "weights": "切片（先頭）と特徴の重み",
    "features": "1件の特徴の列"
  },
  "戻り値": {
    "predicted": "予測値"
  },
  "副作用": [],
  "エラー": []
} */
double predict_value(const std::vector<double>& weights, const std::vector<double>& features) {
    double predicted = weights[0];
    for (std::size_t i = 0; i < features.size(); ++i)
        predicted += weights[i + 1] * features[i];
    return predicted;
}

} // namespace

ProbeResult evaluate_linear_probe(const std::span<const ProbeSample> samples) {
    if (samples.empty())
        throw std::invalid_argument("probe samples must not be empty");
    const std::size_t features = samples.front().features.size();
    if (features == 0)
        throw std::invalid_argument("feature count must be positive");

    // 件数と特徴の数が揃い、値が有限であることを確かめる。
    for (const ProbeSample& sample : samples) {
        if (sample.features.size() != features)
            throw std::invalid_argument("all probe samples must have the same feature count");
        for (const double value : sample.features)
            require_finite_value(value, "probe feature must be finite");
        require_finite_value(sample.label, "probe label must be finite");
    }

    // 先頭に定数項 1 を置いた正規方程式 X^T X w = X^T y を組む。
    const std::size_t dim = features + 1;
    std::vector<std::vector<double>> augmented(dim, std::vector<double>(dim + 1, 0.0));
    for (const ProbeSample& sample : samples) {
        std::vector<double> x(dim, 1.0);
        for (std::size_t i = 0; i < features; ++i)
            x[i + 1] = sample.features[i];
        for (std::size_t i = 0; i < dim; ++i) {
            for (std::size_t j = 0; j < dim; ++j)
                augmented[i][j] += x[i] * x[j];
            augmented[i][dim] += x[i] * sample.label;
        }
    }

    ProbeResult result;
    // 連立一次方程式の解法は representation_probe と regret predictor で共用する（#374）。
    result.weights = minimax_regret::solve_linear_system(augmented);

    // 件ごとの予測値を求め、決定係数と正答率の分子・分母を集める。
    result.predictions.reserve(samples.size());
    double label_sum = 0.0;
    double label_square_sum = 0.0;
    std::size_t correct = 0;
    for (const ProbeSample& sample : samples) {
        const double predicted = predict_value(result.weights, sample.features);
        result.predictions.push_back(predicted);
        label_sum += sample.label;
        label_square_sum += sample.label * sample.label;
        if (std::round(predicted) == std::round(sample.label))
            ++correct;
    }

    const auto count = static_cast<double>(samples.size());
    const double label_mean = label_sum / count;
    double residual_sum = 0.0;
    double total_sum = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double residual = samples[i].label - result.predictions[i];
        const double deviation = samples[i].label - label_mean;
        residual_sum += residual * residual;
        total_sum += deviation * deviation;
    }

    // 正解の分散が0（全件同じ正解）の場合は、決定係数を定義できないため一致の有無で決める。
    // 丸め誤差の目安は「機械イプシロン × 件数 × (1 + 正解の二乗和)」とし、解法の特異判定と同じ考え方に揃える（#289）。
    const double tolerance = std::numeric_limits<double>::epsilon() * count * (1.0 + label_square_sum);
    if (total_sum > tolerance)
        result.r_squared = 1.0 - residual_sum / total_sum;
    else
        result.r_squared = residual_sum <= tolerance ? 1.0 : 0.0;
    result.accuracy = static_cast<double>(correct) / count;
    return result;
}

void verify_probe_result(const ProbeResult& result, const std::size_t sample_count) {
    // 予測値の件数が入力の件数と一致することを確かめる。
    if (result.predictions.size() != sample_count)
        throw std::invalid_argument("probe prediction count must match the sample count");
    for (const double value : result.weights)
        require_finite_value(value, "probe weight must be finite");
    for (const double value : result.predictions)
        require_finite_value(value, "probe prediction must be finite");
    require_finite_value(result.r_squared, "probe r_squared must be finite");
    require_finite_value(result.accuracy, "probe accuracy must be finite");
    if (result.accuracy < 0.0 || result.accuracy > 1.0)
        throw std::invalid_argument("probe accuracy must be within 0 to 1");
}

} // namespace kadoka::representation_probe
