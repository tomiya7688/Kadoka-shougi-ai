#include "kadoka/naive_bayes/naive_bayes.hpp"

/*
{
  "責務": "Naive Bayes の学習・予測を、対数空間で標準ライブラリだけを使って実装する（Issue #481）",
  "依存": ["標準ライブラリのみ"]
}
*/

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::pure_naive_bayes {

namespace {

/*
{
  "責務": { "outcome_index": "結果の種類を配列の添字へ写す" },
  "引数": { "outcome": "結果の種類" },
  "戻り値": { "index": "0 から kOutcomeCount-1 の添字" }
}
*/
std::size_t outcome_index(Outcome outcome) {
    return static_cast<std::size_t>(outcome);
}

/*
{
  "責務": { "validate_schema": "特徴 schema が学習・予測に使える形かを確かめる" },
  "処理": ["特徴数が 1 以上であることを確かめる", "各特徴の bin 数が 1 以上であることを確かめる"],
  "引数": { "schema": "検査する特徴 schema" },
  "エラー": { "std::invalid_argument": "特徴が空、または bin 数が 0" }
}
*/
void validate_schema(const FeatureSchema& schema) {
    if (schema.bin_counts.empty()) {
        throw std::invalid_argument("特徴 schema が空である");
    }
    for (const std::uint32_t count : schema.bin_counts) {
        if (count == 0) {
            throw std::invalid_argument("特徴の bin 数が 0 である");
        }
    }
}

/*
{
  "責務": { "resolve_bin": "特徴の bin 値を、既知 bin の添字または未知 bin の添字へ写す" },
  "処理": [
    "kUnknownBin なら未知 bin の添字（bin 数）を返す",
    "既知 bin の範囲内なら、その値を返す",
    "範囲外なら例外にする"
  ],
  "引数": {
    "bin": "特徴の bin 値",
    "bin_count": "その特徴の既知 bin 数"
  },
  "戻り値": { "index": "0 から bin_count までの添字。bin_count は未知 bin" },
  "エラー": { "std::invalid_argument": "既知 bin の範囲外" }
}
*/
std::size_t resolve_bin(std::uint32_t bin, std::uint32_t bin_count) {
    if (bin == kUnknownBin) {
        return bin_count;
    }
    if (bin >= bin_count) {
        throw std::invalid_argument("特徴の bin 値が bin 数の範囲外である");
    }
    return bin;
}

/*
{
  "責務": { "log_sum_exp": "対数値の列の対数和 log(Σexp(x)) を、最大値を引いて桁落ちを避けて返す" },
  "処理": ["最大値 m を求める", "m + log(Σexp(x - m)) を返す"],
  "引数": { "values": "対数値の列。空であってはならない" },
  "戻り値": { "sum": "対数和" }
}
*/
double log_sum_exp(const std::array<double, kOutcomeCount>& values) {
    const double max_value = *std::max_element(values.begin(), values.end());
    double sum = 0.0;
    for (const double value : values) {
        sum += std::exp(value - max_value);
    }
    return max_value + std::log(sum);
}

} // namespace

/*
{
  "責務": { "value": "勝ちと負けの事後確率の差を評価値として返す" },
  "処理": ["win - loss を返す"],
  "戻り値": { "value": "[-1,1] の評価値" }
}
*/
double Posterior::value() const noexcept {
    return win - loss;
}

/*
{
  "責務": { "train": "学習データからクラス別頻度を数え、Laplace 平滑化した対数確率を持つモデルを作る" },
  "処理": [
    "schema を検証する",
    "各サンプルの特徴数と結果を検証し、クラス件数と bin 頻度を数える",
    "事前確率と尤度を α=1 で平滑化し、対数を取って保存する"
  ],
  "引数": {
    "schema": "特徴の bin 数",
    "samples": "学習データ"
  },
  "戻り値": { "model": "学習済みモデル" },
  "エラー": { "std::invalid_argument": "schema が不正、特徴数の不一致、既知 bin の範囲外" }
}
*/
NaiveBayesModel NaiveBayesModel::train(const FeatureSchema& schema, const std::vector<TrainingSample>& samples) {
    validate_schema(schema);
    const std::size_t feature_count = schema.bin_counts.size();

    // 頻度は [クラス][特徴][bin] で持つ。bin の末尾は未知 bin。
    std::array<std::uint64_t, kOutcomeCount> class_counts{};
    std::vector<std::vector<std::vector<std::uint64_t>>> counts(kOutcomeCount);
    for (auto& per_feature : counts) {
        per_feature.resize(feature_count);
        for (std::size_t f = 0; f < feature_count; ++f) {
            per_feature[f].assign(static_cast<std::size_t>(schema.bin_counts[f]) + 1, 0);
        }
    }

    for (const TrainingSample& sample : samples) {
        if (sample.features.size() != feature_count) {
            throw std::invalid_argument("学習サンプルの特徴数が schema と一致しない");
        }
        const std::size_t cls = outcome_index(sample.outcome);
        ++class_counts[cls];
        for (std::size_t f = 0; f < feature_count; ++f) {
            const std::size_t bin = resolve_bin(sample.features[f], schema.bin_counts[f]);
            ++counts[cls][f][bin];
        }
    }

    const auto total = static_cast<double>(samples.size());
    const double alpha = kLaplaceAlpha;
    std::vector<double> log_prior(kOutcomeCount, 0.0);
    std::vector<std::vector<std::vector<double>>> log_likelihood(kOutcomeCount);
    for (std::size_t cls = 0; cls < kOutcomeCount; ++cls) {
        // 事前確率は (件数+α)/(N+3α)。N が 0 でも一様分布になり、0 にはならない。
        const double prior =
            (static_cast<double>(class_counts[cls]) + alpha) / (total + alpha * static_cast<double>(kOutcomeCount));
        log_prior[cls] = std::log(prior);

        log_likelihood[cls].resize(feature_count);
        for (std::size_t f = 0; f < feature_count; ++f) {
            const std::size_t bins = counts[cls][f].size();
            // 尤度は (件数+α)/(クラス件数+α·bin数)。ゼロ頻度の bin も正の値になる。
            const double denominator = static_cast<double>(class_counts[cls]) + alpha * static_cast<double>(bins);
            log_likelihood[cls][f].resize(bins);
            for (std::size_t b = 0; b < bins; ++b) {
                const double likelihood = (static_cast<double>(counts[cls][f][b]) + alpha) / denominator;
                log_likelihood[cls][f][b] = std::log(likelihood);
            }
        }
    }

    return NaiveBayesModel(schema, static_cast<std::uint64_t>(samples.size()), std::move(log_prior),
                           std::move(log_likelihood));
}

/*
{
  "責務": { "NaiveBayesModel": "学習結果を内部へ移して持つ" },
  "引数": {
    "schema": "特徴の bin 数",
    "sample_count": "学習局面数",
    "log_prior": "クラス別の対数事前確率",
    "log_likelihood": "[クラス][特徴][bin] の対数尤度"
  }
}
*/
NaiveBayesModel::NaiveBayesModel(FeatureSchema schema, std::uint64_t sample_count, std::vector<double> log_prior,
                                 std::vector<std::vector<std::vector<double>>> log_likelihood)
    : schema_(std::move(schema)), sample_count_(sample_count), log_prior_(std::move(log_prior)),
      log_likelihood_(std::move(log_likelihood)) {}

/*
{
  "責務": { "predict": "特徴から勝・引分・負の事後確率を計算する" },
  "処理": [
    "特徴数を検証する",
    "クラスごとに対数事前確率と各特徴の対数尤度を足す",
    "logsumexp で正規化し、確率に戻す"
  ],
  "引数": { "features": "特徴ごとの bin 値" },
  "戻り値": { "posterior": "勝・引分・負の事後確率" },
  "エラー": { "std::invalid_argument": "特徴数の不一致、または既知 bin の範囲外" }
}
*/
Posterior NaiveBayesModel::predict(const std::vector<std::uint32_t>& features) const {
    const std::size_t feature_count = schema_.bin_counts.size();
    if (features.size() != feature_count) {
        throw std::invalid_argument("入力の特徴数が schema と一致しない");
    }

    std::vector<std::size_t> bins(feature_count);
    for (std::size_t f = 0; f < feature_count; ++f) {
        bins[f] = resolve_bin(features[f], schema_.bin_counts[f]);
    }

    std::array<double, kOutcomeCount> scores{};
    for (std::size_t cls = 0; cls < kOutcomeCount; ++cls) {
        double score = log_prior_[cls];
        for (std::size_t f = 0; f < feature_count; ++f) {
            score += log_likelihood_[cls][f][bins[f]];
        }
        scores[cls] = score;
    }

    const double normalizer = log_sum_exp(scores);
    Posterior posterior{};
    posterior.win = std::exp(scores[outcome_index(Outcome::Win)] - normalizer);
    posterior.draw = std::exp(scores[outcome_index(Outcome::Draw)] - normalizer);
    posterior.loss = std::exp(scores[outcome_index(Outcome::Loss)] - normalizer);
    return posterior;
}

/*
{
  "責務": { "schema": "学習時の特徴 schema を返す" },
  "戻り値": { "schema": "特徴の bin 数" }
}
*/
const FeatureSchema& NaiveBayesModel::schema() const noexcept {
    return schema_;
}

/*
{
  "責務": { "sample_count": "学習に使った局面数を返す" },
  "戻り値": { "count": "学習局面数" }
}
*/
std::uint64_t NaiveBayesModel::sample_count() const noexcept {
    return sample_count_;
}

} // namespace kadoka::pure_naive_bayes
