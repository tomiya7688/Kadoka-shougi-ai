#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::naive_bayes {

// 離散特徴の個数。特徴は手番側の視点で作る（Issue #481）
inline constexpr std::size_t kFeatureCount = 5;

// 特徴ごとの bin 数の上限。各特徴の実際の bin 数は kFeatureBinCounts で決まる
inline constexpr std::size_t kMaxBins = 5;

// 特徴ごとの bin 数。順に 素材差・前線の駒数・自玉周囲の駒数・相手玉周囲の自駒数・持ち駒数
inline constexpr std::array<std::size_t, kFeatureCount> kFeatureBinCounts = {5, 4, 4, 4, 4};

/*
{
  "責務": { "FeatureVector": "1 局面の離散特徴を、各特徴の bin 番号で保持する" },
  "フィールド": { "bins": "特徴ごとの bin 番号。kFeatureBinCounts の範囲内" },
  "補足": ["盤面の値域で bin が決まるため、未知の bin は生じない"]
}
*/
struct FeatureVector {
    std::array<std::uint8_t, kFeatureCount> bins{};
};

/*
{
  "責務": { "TrainingExample": "1 局面の特徴と、その局面の手番側が最終的に勝ったかの教師ラベルを保持する" },
  "フィールド": {
    "features": "局面の離散特徴",
    "side_to_move_won": "局面の手番側が、自己生成局の結果で勝ったなら true"
  },
  "補足": ["引き分けと未終局の局は教師を作らない"]
}
*/
struct TrainingExample {
    FeatureVector features{};
    bool side_to_move_won{false};
};

/*
{
  "責務": { "NaiveBayesConfig": "固定 seed の自己生成学習の設定を保持する" },
  "フィールド": {
    "seed": "自己生成局の乱数の種。同じ値なら同じデータと同じモデルになる（暫定 preset、#481）",
    "train_games": "自己生成する局数（暫定 preset、#481）",
    "heldout_every": "局の番号を この値で割った余りが heldout_every - 1 の局を held-out にする。対局単位で分離する（暫定 preset、#481）",
    "max_selfplay_plies": "1 局の打ち切り手数。超えたら引き分けとして教師を作らない（暫定 preset、#481）",
    "laplace_alpha": "Laplace 平滑化の加算値。0 より大きいこと（暫定 preset、#481）"
  },
  "補足": ["自己生成は一様ランダムの合法手で指す。外部棋譜は使わない"]
}
*/
struct NaiveBayesConfig {
    std::uint64_t seed{1};
    std::size_t train_games{40};
    std::size_t heldout_every{5};
    std::uint32_t max_selfplay_plies{400};
    double laplace_alpha{1.0};
};

/*
{
  "責務": { "Dataset": "自己生成局を、学習用と held-out 用に分けて保持する" },
  "フィールド": {
    "train": "学習局の教師",
    "heldout": "held-out 局の教師。学習には使わない"
  },
  "補足": ["分割は局単位で行い、同じ局の局面が両方に入ることはない"]
}
*/
struct Dataset {
    std::vector<TrainingExample> train;
    std::vector<TrainingExample> heldout;
};

/*
{
  "責務": { "extract_features": "局面から、手番側の視点の離散特徴を作る" },
  "処理": [
    "素材差を、手番側の盤上と持ち駒の価値から相手側を引いて求め、5 段階に分ける",
    "手番側の非玉駒のうち敵陣寄りの 3 段の駒数を 0 から 3 で丸める",
    "手番側の玉の周囲 8 マスにある手番側の非玉駒数を 0 から 3 で丸める",
    "相手玉の周囲 8 マスにある手番側の非玉駒数を 0 から 3 で丸める",
    "手番側の持ち駒数を 0、1 から 2、3 から 5、6 以上の 4 段に分ける"
  ],
  "引数": { "position": "特徴を作る局面（変更しない）" },
  "戻り値": { "features": "手番側の視点の離散特徴" },
  "補足": ["玉が盤上に無い局面では、その玉に関する特徴を 0 とする"]
}
*/
[[nodiscard]] FeatureVector extract_features(const Position& position);

/*
{
  "責務": { "generate_selfplay_dataset": "固定 seed の一様ランダム自己対局から、局単位で学習用と held-out 用の教師を作る" },
  "処理": [
    "各局の乱数の種を seed と局番号から作り、局を独立に進める",
    "各手は Core の合法手から乱数で選ぶ。千日手と終局は Core の判定を使う",
    "勝敗が付いた局だけ、局面ごとの教師を作る。勝敗が付かない局は捨てる",
    "局番号で held-out の局を決め、教師を分けて追加する"
  ],
  "引数": { "config": "学習の設定" },
  "戻り値": { "dataset": "学習用と held-out 用の教師" },
  "副作用": "なし"
}
*/
[[nodiscard]] Dataset generate_selfplay_dataset(const NaiveBayesConfig& config);

/*
{
  "責務": { "NaiveBayesModel": "特徴ごと・bin ごと・勝敗ごとの件数から、Laplace 平滑化した Naive Bayes の事後確率を求める" },
  "処理": [
    "学習時に件数を数え、事前確率と条件付き確率の分母を平滑化する",
    "予測時は対数の和で尤度を求め、logsumexp で正規化して手番側の勝ち確率を返す"
  ],
  "フィールド": {
    "counts_": "特徴・bin・勝敗ごとの件数",
    "totals_": "勝敗ごとの件数",
    "alpha_": "Laplace 平滑化の加算値"
  },
  "補足": [
    "学習後は値を変えない。対局中の checkpoint として固定して使う",
    "特徴の独立を仮定しているため、確率は相関を無視した近似になる（#481 の測定対象）"
  ]
}
*/
class NaiveBayesModel {
  public:
    /*
    {
      "責務": { "NaiveBayesModel": "件数を 0 にした空のモデルを作る（平滑化の加算値は 1）" }
    }
    */
    NaiveBayesModel();

    /*
    {
      "責務": { "train": "教師から件数を数え、平滑化の加算値を設定したモデルを作る" },
      "処理": ["教師を 1 件ずつ見て、特徴の bin と勝敗の件数を増やす"],
      "引数": {
        "examples": "学習用の教師",
        "alpha": "Laplace 平滑化の加算値。0 より大きいこと"
      },
      "戻り値": { "model": "学習済みモデル" },
      "エラー": { "std::invalid_argument": "alpha が 0 以下、または NaN" }
    }
    */
    [[nodiscard]] static NaiveBayesModel train(std::span<const TrainingExample> examples, double alpha);

    /*
    {
      "責務": { "win_probability": "局面の手番側が勝つ事後確率を返す" },
      "処理": [
        "勝敗ごとに、事前確率と各特徴の平滑化した条件付き確率の対数を足す",
        "logsumexp で正規化し、手番側が勝つ確率を返す"
      ],
      "引数": { "features": "局面の離散特徴" },
      "戻り値": { "probability": "手番側が勝つ確率。0 から 1" }
    }
    */
    [[nodiscard]] double win_probability(const FeatureVector& features) const;

    /*
    {
      "責務": { "log_loss": "教師の集合に対する平均の対数損失を返す（予測誤差の指標）" },
      "処理": ["各教師の勝ち確率を求め、正解の確率の対数を平均して符号を反転する"],
      "引数": { "examples": "評価する教師の集合" },
      "戻り値": { "loss": "平均の対数損失。空なら 0" }
    }
    */
    [[nodiscard]] double log_loss(std::span<const TrainingExample> examples) const;

    /*
    {
      "責務": { "accuracy": "勝ち確率が 0.5 以上なら勝ちと予測し、その正答率を返す" },
      "引数": { "examples": "評価する教師の集合" },
      "戻り値": { "rate": "正答率。空なら 0" }
    }
    */
    [[nodiscard]] double accuracy(std::span<const TrainingExample> examples) const;

    /*
    {
      "責務": { "serialize": "件数と平滑化の加算値を、再現の比較に使う文字列へ書き出す" },
      "戻り値": { "text": "1 行 1 項目の文字列。同じ学習結果なら同じ文字列になる" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "parameter_bytes": "件数の表が使うメモリの概算を返す（測定用）" },
      "戻り値": { "bytes": "件数の配列の大きさ（バイト）" }
    }
    */
    [[nodiscard]] std::size_t parameter_bytes() const;

    /*
    {
      "責務": { "total_examples": "学習に使った教師の件数を返す" },
      "戻り値": { "count": "勝敗の件数の合計" }
    }
    */
    [[nodiscard]] std::uint64_t total_examples() const;

  private:
    // 特徴・bin・勝敗ごとの件数。勝敗は 0 が負け、1 が勝ち
    std::array<std::array<std::array<std::uint64_t, 2>, kMaxBins>, kFeatureCount> counts_{};
    std::array<std::uint64_t, 2> totals_{};
    double alpha_{1.0};
};

/*
{
  "責務": { "train_naive_bayes": "設定から自己生成局の学習用教師だけを使って、学習済みモデルを作る" },
  "処理": ["generate_selfplay_dataset で教師を作り、学習用の局だけで NaiveBayesModel::train を行う"],
  "引数": { "config": "学習の設定" },
  "戻り値": { "model": "学習済みモデル。held-out の局は含まない" },
  "副作用": "なし"
}
*/
[[nodiscard]] NaiveBayesModel train_naive_bayes(const NaiveBayesConfig& config);

} // namespace kadoka::shogi::naive_bayes
