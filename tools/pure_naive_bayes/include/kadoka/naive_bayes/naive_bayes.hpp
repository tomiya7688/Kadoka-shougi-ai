#pragma once

/*
{
  "責務": "離散化された盤面特徴の条件付き頻度から、勝・引分・負の事後確率を計算する純粋な Naive Bayes 分類器を提供する（Issue #481）",
  "依存": ["標準ライブラリのみ"]
}
*/

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace kadoka::pure_naive_bayes {

// 未知の bin を表す値。学習時に見ていない特徴値はこの値で表し、各特徴の末尾の未知 bin へ写す。
inline constexpr std::uint32_t kUnknownBin = std::numeric_limits<std::uint32_t>::max();

// 保存形式のバージョン。形式を変えたら上げる（Issue #481）。
inline constexpr std::uint32_t kSchemaVersion = 1;

// Laplace 平滑化の擬似カウント。Issue #481 の実装仕様 v1 に従い 1 に固定する。
inline constexpr double kLaplaceAlpha = 1.0;

// 結果の種類。学習ラベルと予測の両方で使う。値は配列の添字になる。
enum class Outcome : std::uint8_t {
    Win = 0,
    Draw = 1,
    Loss = 2,
};

// Outcome の種類数。
inline constexpr std::size_t kOutcomeCount = 3;

/*
{
  "責務": { "FeatureSchema": "各特徴の既知 bin 数を保持する。未知 bin は内部で末尾に追加される" },
  "フィールド": {
    "bin_counts": "特徴ごとの既知 bin 数。空であってはならず、各要素は 1 以上であること"
  },
  "補足": ["特徴の離散化（閾値の決め方）は呼び出し側が train の盤面だけから決める"]
}
*/
struct FeatureSchema {
    std::vector<std::uint32_t> bin_counts{};
};

/*
{
  "責務": { "TrainingSample": "1 局面分の離散化特徴と、その局面の結果を保持する" },
  "フィールド": {
    "features": "特徴ごとの bin 値。既知 bin は 0 以上 bin 数未満、未知は kUnknownBin",
    "outcome": "根の手番から見た結果（Win は勝ち、Loss は負け）"
  }
}
*/
struct TrainingSample {
    std::vector<std::uint32_t> features{};
    Outcome outcome{Outcome::Draw};
};

/*
{
  "責務": { "Posterior": "勝・引分・負の事後確率を保持する" },
  "フィールド": {
    "win": "勝ちの事後確率。[0,1]",
    "draw": "引分の事後確率。[0,1]",
    "loss": "負けの事後確率。[0,1]"
  },
  "補足": ["3 つの和は 1 になる（浮動小数の誤差を除く）"]
}
*/
struct Posterior {
    double win{0.0};
    double draw{0.0};
    double loss{0.0};

    /*
    {
      "責務": { "value": "勝ちと負けの事後確率の差を評価値として返す" },
      "処理": ["win - loss を返す"],
      "戻り値": { "value": "[-1,1] の評価値。正なら勝ちやすい" },
      "補足": ["符号を反転するには勝ちと負けのラベルを入れ替えて学習する（単体試験で確かめる）"]
    }
    */
    [[nodiscard]] double value() const noexcept;
};

/*
{
  "責務": { "NaiveBayesModel": "学習後に固定された Naive Bayes の事後確率を計算する。学習後は変更しない" },
  "処理": [
    "train でクラス別の頻度を数え、Laplace 平滑化（α=1）した対数事前確率と対数尤度を作る",
    "predict で対数事前確率と各特徴の対数尤度を足し、logsumexp で正規化して事後確率を返す"
  ],
  "フィールド": {
    "schema_": "特徴の bin 数",
    "sample_count_": "学習に使った局面数",
    "log_prior_": "クラス別の対数事前確率",
    "log_likelihood_": "[クラス][特徴][bin] の対数尤度。bin の末尾が未知 bin"
  },
  "補足": [
    "対数空間で集計するため、特徴数が多くても確率が 0 に潰れて NaN にならない",
    "乱数を使わないため、同じ学習データと入力なら同じ結果になる"
  ]
}
*/
class NaiveBayesModel {
  public:
    /*
    {
      "責務": { "train": "学習データからクラス別頻度を数え、平滑化した対数確率を持つモデルを作る" },
      "処理": [
        "schema を検証し、各特徴の bin 数に未知 bin を 1 つ足す",
        "各サンプルの特徴をクラス別・特徴別の bin 頻度へ数える",
        "事前確率は (件数+α)/(N+3α)、尤度は (件数+α)/(クラス件数+α·bin数) とし対数を取る"
      ],
      "引数": {
        "schema": "特徴の bin 数",
        "samples": "学習データ。空でもよい（その場合は一様分布になる）"
      },
      "戻り値": { "model": "学習済みモデル" },
      "エラー": {
        "std::invalid_argument": "schema が空、bin 数が 0、特徴数の不一致、既知 bin の範囲外"
      }
    }
    */
    [[nodiscard]] static NaiveBayesModel train(const FeatureSchema& schema, const std::vector<TrainingSample>& samples);

    /*
    {
      "責務": { "predict": "特徴から勝・引分・負の事後確率を計算する" },
      "処理": [
        "特徴数を検証し、各特徴の bin を既知または未知へ写す",
        "クラスごとに対数事前確率と各特徴の対数尤度を足す",
        "logsumexp で正規化し、確率に戻す"
      ],
      "引数": { "features": "特徴ごとの bin 値。既知は範囲内、未知は kUnknownBin" },
      "戻り値": { "posterior": "勝・引分・負の事後確率" },
      "エラー": { "std::invalid_argument": "特徴数の不一致、または既知 bin の範囲外" }
    }
    */
    [[nodiscard]] Posterior predict(const std::vector<std::uint32_t>& features) const;

    /*
    {
      "責務": { "schema": "学習時の特徴 schema を返す" },
      "戻り値": { "schema": "特徴の bin 数" }
    }
    */
    [[nodiscard]] const FeatureSchema& schema() const noexcept;

    /*
    {
      "責務": { "sample_count": "学習に使った局面数を返す" },
      "戻り値": { "count": "学習局面数" }
    }
    */
    [[nodiscard]] std::uint64_t sample_count() const noexcept;

  private:
    /*
    {
      "責務": { "NaiveBayesModel": "学習結果を内部へ移して持つ。外部からは train で作る" },
      "引数": {
        "schema": "特徴の bin 数",
        "sample_count": "学習局面数",
        "log_prior": "クラス別の対数事前確率",
        "log_likelihood": "[クラス][特徴][bin] の対数尤度"
      }
    }
    */
    NaiveBayesModel(FeatureSchema schema, std::uint64_t sample_count, std::vector<double> log_prior,
                    std::vector<std::vector<std::vector<double>>> log_likelihood);

    FeatureSchema schema_{};
    std::uint64_t sample_count_{0};
    std::vector<double> log_prior_{};
    std::vector<std::vector<std::vector<double>>> log_likelihood_{};
};

} // namespace kadoka::pure_naive_bayes
