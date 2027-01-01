#include "kadoka/svm/svm_classifier.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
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
  "責務": { "require_positive_finite": "値が正の有限値であることを確かめる" },
  "引数": { "value": "確かめる値", "what": "エラー文に入れる名前" },
  "エラー": { "std::invalid_argument": "正の有限値でないとき" }
}
*/
void require_positive_finite(double value, const char* what) {
    if (!std::isfinite(value) || value <= 0.0) {
        throw std::invalid_argument(std::string(what) + " は正の有限値である必要があります");
    }
}

/*
{
  "責務": { "count_labels": "ラベルが +1 と -1 のみであることを確かめ、正例と負例の数を数える" },
  "引数": { "labels": "確かめるラベル" },
  "戻り値": { "counts": "正例の数と負例の数の組" },
  "エラー": { "std::invalid_argument": "ラベルが +1 と -1 以外のとき" }
}
*/
std::pair<std::size_t, std::size_t> count_labels(const std::vector<int>& labels) {
    std::size_t positives = 0;
    std::size_t negatives = 0;
    for (const int label : labels) {
        if (label == 1) {
            ++positives;
        } else if (label == -1) {
            ++negatives;
        } else {
            throw std::invalid_argument("ラベルは +1 か -1 である必要があります");
        }
    }
    return {positives, negatives};
}

/*
{
  "責務": { "uniform_below": "0 以上 bound 未満の一様な整数を mt19937_64 の生の出力から作る" },
  "引数": { "engine": "乱数の生成器", "bound": "上限。1 以上" },
  "戻り値": { "value": "0 以上 bound 未満の整数" },
  "処理": ["剰余で割る前に、偏りが出る末尾の値を棄却する"]
}
*/
std::size_t uniform_below(std::mt19937_64& engine, std::size_t bound) {
    const std::uint64_t range = static_cast<std::uint64_t>(bound);
    const std::uint64_t limit =
        std::numeric_limits<std::uint64_t>::max() - (std::numeric_limits<std::uint64_t>::max() % range);
    std::uint64_t draw = engine();
    while (draw >= limit) {
        draw = engine();
    }
    return static_cast<std::size_t>(draw % range);
}

/*
{
  "責務": { "epoch_order": "0 から n-1 の列を Fisher-Yates 法で並べ替える" },
  "引数": { "count": "要素数", "engine": "乱数の生成器。呼び出しごとに状態が進む" },
  "戻り値": { "order": "並べ替えた添字の列" }
}
*/
std::vector<std::size_t> epoch_order(std::size_t count, std::mt19937_64& engine) {
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), std::size_t{0});
    for (std::size_t i = count; i > 1; --i) {
        std::swap(order[i - 1], order[uniform_below(engine, i)]);
    }
    return order;
}

/*
{
  "責務": { "dot": "2 つのベクトルの内積を返す。次元が一致する前提" },
  "引数": { "lhs": "一方のベクトル", "rhs": "もう一方のベクトル" },
  "戻り値": { "value": "内積" }
}
*/
double dot(const std::vector<double>& lhs, const std::vector<double>& rhs) {
    double sum = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        sum += lhs[i] * rhs[i];
    }
    return sum;
}

} // namespace

double LinearSvmClassifier::decision_value(const std::vector<double>& raw_features) const {
    if (weights.size() != standardizer.dimension()) {
        throw std::invalid_argument("判別器の重みと標準化器の次元が一致しません");
    }
    const std::vector<double> z = standardizer.transform(raw_features);
    return bias + dot(weights, z);
}

std::size_t LinearSvmClassifier::inference_terms() const noexcept {
    return weights.size();
}

LinearSvmClassifier train_linear_svm(const std::vector<std::vector<double>>& rows, const std::vector<int>& labels,
                                     const LinearClassifierPreset& preset, LinearClassifierReport* report) {
    if (rows.empty()) {
        throw std::invalid_argument("学習行が空です");
    }
    if (rows.size() != labels.size()) {
        throw std::invalid_argument("行数とラベル数が一致しません");
    }
    if (rows.size() > preset.max_train_rows) {
        throw std::invalid_argument("学習行数が max_train_rows を超えています");
    }
    require_positive_finite(preset.lambda, "lambda");
    require_positive_finite(preset.margin, "margin");
    if (preset.epochs == 0) {
        throw std::invalid_argument("epochs は 1 以上である必要があります");
    }
    const auto [positives, negatives] = count_labels(labels);
    // 正と負の両方が無いと判別境界を定義できないため、学習では両方を要求する（#479）。
    if (positives == 0 || negatives == 0) {
        throw std::invalid_argument("学習には正例と負例の両方が必要です");
    }

    // 標準化器は学習行だけで fit する（#479）。
    LinearSvmClassifier classifier;
    classifier.standardizer.fit(rows);
    const std::size_t dim = classifier.standardizer.dimension();

    std::vector<std::vector<double>> standardized;
    standardized.reserve(rows.size());
    for (const auto& row : rows) {
        standardized.push_back(classifier.standardizer.transform(row));
    }

    // Pegasos（#479）: 目的関数 lambda/2 |w|^2 + 平均 hinge 損失。bias は正則化しない。
    std::vector<double> w(dim, 0.0);
    double b = 0.0;
    const double radius = 1.0 / std::sqrt(preset.lambda);
    std::mt19937_64 engine(preset.seed);
    std::uint64_t t = 1;
    std::size_t updates = 0;

    for (std::uint32_t epoch = 0; epoch < preset.epochs; ++epoch) {
        const std::vector<std::size_t> order = epoch_order(rows.size(), engine);
        for (const std::size_t index : order) {
            // 学習率 eta = 1/(lambda t)。t は全更新を通した通し番号（#479）。
            const double eta = 1.0 / (preset.lambda * static_cast<double>(t));
            ++t;

            const std::vector<double>& z = standardized[index];
            const double y = static_cast<double>(labels[index]);
            const double score = b + dot(w, z);

            // 重みの L2 縮小は全重みに掛ける（#479）。
            const double shrink = 1.0 - eta * preset.lambda;
            for (double& value : w) {
                value *= shrink;
            }

            // マージン違反の行だけで勾配方向へ動かす（#479）。
            if (y * score < preset.margin) {
                for (std::size_t j = 0; j < dim; ++j) {
                    w[j] += eta * y * z[j];
                }
                b += eta * y;
                ++updates;
            }

            // Pegasos の射影。|w| を 1/sqrt(lambda) 以下に保つ（#479）。
            const double norm = std::sqrt(dot(w, w));
            if (norm > radius) {
                const double scale = radius / norm;
                for (double& value : w) {
                    value *= scale;
                }
            }
        }
    }

    classifier.weights = std::move(w);
    classifier.bias = b;

    if (report != nullptr) {
        report->epochs_run = preset.epochs;
        report->updates = updates;
        report->train_rows = rows.size();
        report->positive_rows = positives;
        report->negative_rows = negatives;
    }
    return classifier;
}

double mean_hinge_loss(const LinearSvmClassifier& classifier, const std::vector<std::vector<double>>& rows,
                       const std::vector<int>& labels, double margin) {
    if (rows.empty()) {
        throw std::invalid_argument("評価行が空です");
    }
    if (rows.size() != labels.size()) {
        throw std::invalid_argument("行数とラベル数が一致しません");
    }
    require_positive_finite(margin, "margin");
    count_labels(labels);

    double total = 0.0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const double y = static_cast<double>(labels[i]);
        const double loss = margin - y * classifier.decision_value(rows[i]);
        total += std::max(0.0, loss);
    }
    return total / static_cast<double>(rows.size());
}

} // namespace kadoka::shogi::svm
