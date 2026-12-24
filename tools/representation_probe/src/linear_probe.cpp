#include "kadoka/representation_probe/linear_probe.hpp"

#include "kadoka/minimax_regret/linear_solver.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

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

/* {
  "責務": {
    "check_samples": "診断データの件数・特徴の数の一致・値の有限性を検証し、特徴の数を返す"
  },
  "処理": [
    "件数が1以上かを確かめる",
    "特徴の数が1以上で、全件で揃っているかを確かめる",
    "特徴と正解ラベルが有限かを確かめる"
  ],
  "引数": {
    "samples": "診断データの列"
  },
  "戻り値": {
    "features": "特徴の数"
  },
  "副作用": [],
  "エラー": [
    "件数0・特徴の数0・特徴の数の不一致・非有限値は invalid_argument"
  ]
} */
std::size_t check_samples(const std::span<const ProbeSample> samples) {
    if (samples.empty())
        throw std::invalid_argument("probe samples must not be empty");
    const std::size_t features = samples.front().features.size();
    if (features == 0)
        throw std::invalid_argument("feature count must be positive");
    for (const ProbeSample& sample : samples) {
        if (sample.features.size() != features)
            throw std::invalid_argument("all probe samples must have the same feature count");
        for (const double value : sample.features)
            require_finite_value(value, "probe feature must be finite");
        require_finite_value(sample.label, "probe label must be finite");
    }
    return features;
}

/* {
  "責務": {
    "score_with_weights": "与えられた重みで各件を予測し、決定係数と正答率を測る"
  },
  "処理": [
    "特徴の数が重みの数と合うかを確かめ、データを検査する",
    "各件の予測値を求める",
    "決定係数と正答率を計算する（決定係数の分母は、このデータ自身の正解の平均を基準にする）"
  ],
  "引数": {
    "weights": "切片（先頭）と特徴の重み",
    "samples": "評価する診断データの列"
  },
  "戻り値": {
    "result": "重み・予測値・決定係数・正答率"
  },
  "副作用": [],
  "エラー": [
    "データの検査に失敗した場合、または特徴の数が重みと合わない場合は invalid_argument"
  ]
} */
ProbeResult score_with_weights(std::vector<double> weights, const std::span<const ProbeSample> samples) {
    const std::size_t features = check_samples(samples);
    if (weights.size() != features + 1)
        throw std::invalid_argument("probe feature count must match the weights");

    ProbeResult result;
    result.weights = std::move(weights);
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
    const double tolerance = 1e-12 * (1.0 + label_square_sum);
    if (total_sum > tolerance)
        result.r_squared = 1.0 - residual_sum / total_sum;
    else
        result.r_squared = residual_sum <= tolerance ? 1.0 : 0.0;
    result.accuracy = static_cast<double>(correct) / count;
    return result;
}

} // namespace

ProbeResult evaluate_linear_probe(const std::span<const ProbeSample> samples) {
    const std::size_t features = check_samples(samples);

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

    // 連立一次方程式の解法は representation_probe と regret predictor で共用する（#374）。
    std::vector<double> weights = minimax_regret::solve_linear_system(augmented);
    return score_with_weights(std::move(weights), samples);
}

ProbeResult evaluate_held_out_probe(const std::span<const ProbeSample> train, const std::span<const ProbeSample> test) {
    // 評価データを先に検査し、学習データの特異より件数の誤りを優先して拒否する。
    check_samples(test);
    const ProbeResult fitted = evaluate_linear_probe(train);
    return score_with_weights(fitted.weights, test);
}

std::vector<std::size_t> assign_fold_ids(const std::size_t sample_count, const std::size_t fold_count) {
    if (fold_count == 0)
        throw std::invalid_argument("fold count must be positive");
    std::vector<std::size_t> fold_ids(sample_count);
    for (std::size_t i = 0; i < sample_count; ++i)
        fold_ids[i] = i % fold_count;
    return fold_ids;
}

CrossValidationResult cross_validate_linear_probe(const std::span<const ProbeSample> samples,
                                                  const std::size_t fold_count) {
    check_samples(samples);
    if (fold_count < 2 || fold_count > samples.size())
        throw std::invalid_argument("fold count must be at least 2 and at most the sample count");

    const std::vector<std::size_t> fold_ids = assign_fold_ids(samples.size(), fold_count);
    CrossValidationResult result;
    result.folds.reserve(fold_count);
    for (std::size_t fold = 0; fold < fold_count; ++fold) {
        // この分割を評価データ、それ以外を学習データとして汎化の診断を行う。
        std::vector<ProbeSample> train;
        std::vector<ProbeSample> test;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fold_ids[i] == fold)
                test.push_back(samples[i]);
            else
                train.push_back(samples[i]);
        }
        const ProbeResult held_out = evaluate_held_out_probe(train, test);
        result.folds.push_back(ProbeScore{held_out.r_squared, held_out.accuracy});
    }

    // 分割ごとの決定係数と正答率の平均を求める。
    const auto count = static_cast<double>(fold_count);
    for (const ProbeScore& score : result.folds) {
        result.mean_r_squared += score.r_squared / count;
        result.mean_accuracy += score.accuracy / count;
    }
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
