#include "kadoka/naive_bayes/naive_bayes_model.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::naive_bayes {

namespace {

/*
{
  "責務": { "check_values": "特徴の値の列が特徴数と一致し、各カテゴリ番号が範囲内かを検査する" },
  "処理": [
    "値の個数が特徴数と一致するかを確かめる",
    "各値が対応する特徴のカテゴリ数より小さいかを確かめる"
  ],
  "引数": {
    "category_counts": "特徴ごとのカテゴリ数",
    "values": "検査する特徴の値の列"
  },
  "戻り値": { "ok": "検査が通ればなし（例外で失敗を伝える）" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "個数の不一致またはカテゴリ番号の範囲外" }
}
*/
void check_values(const std::vector<std::size_t>& category_counts, const std::vector<std::size_t>& values) {
    if (values.size() != category_counts.size()) {
        throw std::invalid_argument("feature count does not match the model");
    }
    for (std::size_t feature = 0; feature < values.size(); ++feature) {
        if (values[feature] >= category_counts[feature]) {
            throw std::invalid_argument("category index is out of range");
        }
    }
}

} // namespace

/*
{
  "責務": { "fit": "学習データから加算平滑化した条件付き頻度のモデルを作る" },
  "処理": [
    "カテゴリ数と alpha を検査する",
    "学習データの特徴値を検査しながら正例・負例の出現数を数える",
    "出現数に alpha を足して、対数確率と事前の対数オッズを作る"
  ],
  "引数": {
    "category_counts": "特徴ごとのカテゴリ数（各1以上）",
    "examples": "学習データ",
    "alpha": "加算平滑化の値（0より大きい）"
  },
  "戻り値": { "model": "学習済みモデル" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "カテゴリ数が0、alpha が0以下、特徴数の不一致、カテゴリ番号の範囲外" }
}
*/
NaiveBayesModel NaiveBayesModel::fit(const std::vector<std::size_t>& category_counts,
                                     const std::vector<LabeledExample>& examples, double alpha) {
    if (!(alpha > 0.0)) {
        throw std::invalid_argument("smoothing alpha must be positive");
    }
    for (const std::size_t count : category_counts) {
        if (count == 0) {
            throw std::invalid_argument("each feature needs at least one category");
        }
    }

    NaiveBayesModel model;
    model.category_counts_ = category_counts;

    // 出現数を特徴ごと・カテゴリごとに数える（正例と負例で分ける）
    std::vector<std::vector<std::size_t>> count_pos(category_counts.size());
    std::vector<std::vector<std::size_t>> count_neg(category_counts.size());
    for (std::size_t feature = 0; feature < category_counts.size(); ++feature) {
        count_pos[feature].assign(category_counts[feature], 0);
        count_neg[feature].assign(category_counts[feature], 0);
    }
    for (const LabeledExample& example : examples) {
        check_values(category_counts, example.values);
        if (example.positive) {
            ++model.positives_;
        } else {
            ++model.negatives_;
        }
        for (std::size_t feature = 0; feature < example.values.size(); ++feature) {
            if (example.positive) {
                ++count_pos[feature][example.values[feature]];
            } else {
                ++count_neg[feature][example.values[feature]];
            }
        }
    }

    // 事前の対数オッズ。両方の数に alpha を足して 0 除算を避ける
    model.prior_log_odds_ = std::log((static_cast<double>(model.positives_) + alpha) /
                                     (static_cast<double>(model.negatives_) + alpha));

    // 各特徴の条件付き確率を加算平滑化で作り、対数にする
    model.log_prob_pos_.resize(category_counts.size());
    model.log_prob_neg_.resize(category_counts.size());
    for (std::size_t feature = 0; feature < category_counts.size(); ++feature) {
        const double categories = static_cast<double>(category_counts[feature]);
        const double denom_pos = static_cast<double>(model.positives_) + alpha * categories;
        const double denom_neg = static_cast<double>(model.negatives_) + alpha * categories;
        model.log_prob_pos_[feature].resize(category_counts[feature]);
        model.log_prob_neg_[feature].resize(category_counts[feature]);
        for (std::size_t value = 0; value < category_counts[feature]; ++value) {
            model.log_prob_pos_[feature][value] =
                std::log((static_cast<double>(count_pos[feature][value]) + alpha) / denom_pos);
            model.log_prob_neg_[feature][value] =
                std::log((static_cast<double>(count_neg[feature][value]) + alpha) / denom_neg);
        }
    }
    return model;
}

/*
{
  "責務": { "log_odds": "特徴の値から勝ちの対数オッズを計算する" },
  "処理": [
    "特徴数と値の範囲を検査する",
    "事前の対数オッズに各特徴の対数尤度比（正例の対数確率 - 負例の対数確率）を足す"
  ],
  "引数": { "values": "特徴ごとのカテゴリ番号" },
  "戻り値": { "log_odds": "対数オッズ（正なら正例寄り）" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "特徴数の不一致またはカテゴリ番号の範囲外" }
}
*/
double NaiveBayesModel::log_odds(const std::vector<std::size_t>& values) const {
    check_values(category_counts_, values);
    double total = prior_log_odds_;
    for (std::size_t feature = 0; feature < values.size(); ++feature) {
        total += log_prob_pos_[feature][values[feature]] - log_prob_neg_[feature][values[feature]];
    }
    return total;
}

/*
{
  "責務": { "feature_count": "モデルの特徴数を返す" },
  "戻り値": { "count": "特徴数" }
}
*/
std::size_t NaiveBayesModel::feature_count() const noexcept {
    return category_counts_.size();
}

/*
{
  "責務": { "positive_count": "学習に使った正例の数を返す" },
  "戻り値": { "count": "正例の数" }
}
*/
std::size_t NaiveBayesModel::positive_count() const noexcept {
    return positives_;
}

/*
{
  "責務": { "negative_count": "学習に使った負例の数を返す" },
  "戻り値": { "count": "負例の数" }
}
*/
std::size_t NaiveBayesModel::negative_count() const noexcept {
    return negatives_;
}

} // namespace kadoka::naive_bayes
