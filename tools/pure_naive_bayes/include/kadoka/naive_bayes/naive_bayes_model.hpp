#pragma once

#include <cstddef>
#include <vector>

namespace kadoka::naive_bayes {

/*
{
  "責務": { "LabeledExample": "離散化された特徴の値と勝敗の正解ラベルを1件保持する" },
  "フィールド": {
    "values": "特徴ごとのカテゴリ番号の列。各要素は対応する特徴のカテゴリ数より小さいこと",
    "positive": "正例（対象の手番側が勝つ）なら true、負例なら false"
  }
}
*/
struct LabeledExample {
    std::vector<std::size_t> values{};
    bool positive = false;
};

/*
{
  "責務": { "NaiveBayesModel": "カテゴリ特徴の条件付き頻度を加算平滑化して保持し、勝敗の対数オッズを計算する（特徴独立の仮定に従う）" },
  "処理": [
    "fit で正例・負例ごとに各特徴のカテゴリの出現数を数え、加算平滑化した対数確率を作る",
    "log_odds で事前の対数オッズに各特徴の対数尤度比を足し、正なら正例寄り"
  ],
  "フィールド": {
    "category_counts_": "特徴ごとのカテゴリ数",
    "log_prob_pos_": "正例での特徴ごと・カテゴリごとの対数確率",
    "log_prob_neg_": "負例での特徴ごと・カテゴリごとの対数確率",
    "prior_log_odds_": "学習データ上の事前の対数オッズ（平滑化済み）",
    "positives_": "学習に使った正例の数",
    "negatives_": "学習に使った負例の数"
  },
  "補足": [
    "学習後は値を変えない（対局中の checkpoint 固定）",
    "学習データが無い時は事前も尤度も一様になり、対数オッズは 0 を返す"
  ]
}
*/
class NaiveBayesModel {
  public:
    // {
    //   責務: [NaiveBayesModel: 空のモデルを作る（特徴数0、対数オッズは常に0）],
    //   引数: [なし],
    //   戻り値: [model: 空のモデル],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    NaiveBayesModel() = default;

    // {
    //   責務: [fit: 学習データから加算平滑化した条件付き頻度のモデルを作る],
    //   処理: [1: 特徴数とカテゴリ番号の範囲を検査する] [2: 正例・負例の出現数を数える] [3: 加算平滑化した対数確率と事前を作る],
    //   引数: [category_counts: 特徴ごとのカテゴリ数（各1以上）] [examples: 学習データ] [alpha: 加算平滑化の値（0より大きい）],
    //   戻り値: [model: 学習済みモデル],
    //   副作用: [なし],
    //   エラー: [カテゴリ数が0、alpha が0以下、特徴数の不一致、カテゴリ番号の範囲外なら std::invalid_argument]
    // }
    [[nodiscard]] static NaiveBayesModel fit(const std::vector<std::size_t>& category_counts,
                                             const std::vector<LabeledExample>& examples, double alpha);

    // {
    //   責務: [log_odds: 特徴の値から勝ちの対数オッズ（正なら正例寄り）を計算する],
    //   処理: [1: 特徴数を検査する] [2: 事前の対数オッズに各特徴の対数尤度比を足す],
    //   引数: [values: 特徴ごとのカテゴリ番号（学習時と同じ特徴数）],
    //   戻り値: [log_odds: 対数オッズ（自然対数）],
    //   副作用: [なし],
    //   エラー: [特徴数が一致しない、またはカテゴリ番号が範囲外なら std::invalid_argument]
    // }
    [[nodiscard]] double log_odds(const std::vector<std::size_t>& values) const;

    // {
    //   責務: [feature_count: モデルの特徴数を返す],
    //   引数: [なし],
    //   戻り値: [count: 特徴数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t feature_count() const noexcept;

    // {
    //   責務: [positive_count: 学習に使った正例の数を返す],
    //   引数: [なし],
    //   戻り値: [count: 正例の数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t positive_count() const noexcept;

    // {
    //   責務: [negative_count: 学習に使った負例の数を返す],
    //   引数: [なし],
    //   戻り値: [count: 負例の数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t negative_count() const noexcept;

  private:
    std::vector<std::size_t> category_counts_{};
    std::vector<std::vector<double>> log_prob_pos_{};
    std::vector<std::vector<double>> log_prob_neg_{};
    double prior_log_odds_ = 0.0;
    std::size_t positives_ = 0;
    std::size_t negatives_ = 0;
};

} // namespace kadoka::naive_bayes
