#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::gradient_boosting {

/*
{
  "責務": { "Matrix": "特徴行列。1 行が 1 局面の固定特徴ベクトルに対応する" }
}
*/
using Matrix = std::vector<std::vector<double>>;

/*
{
  "責務": { "GradientBoostingConfig": "逐次木の木数・shrinkage・木の深さ・早期停止の設定を保持する" },
  "フィールド": {
    "rounds": "追加する木の上限数。0 なら木を作らず初期値だけを返す（暫定 preset、#478）",
    "learning_rate": "各木の寄与を縮める係数 η。(0, 1] の値であること（暫定 preset、#478）",
    "max_depth": "木の最大深さ。0 なら葉 1 つ（定数）の木になる（暫定 preset、#478）",
    "min_leaf": "葉に必要な最小サンプル数。1 以上であること（暫定 preset、#478）",
    "patience": "検証 MSE が改善しなくなってから打ち切るまでの連続ラウンド数。1 以上（暫定 preset、#478）"
  },
  "補足": ["既定値は Issue #478 の実装仕様 v1（rounds=100、learning_rate=0.05、深さ 3、heldout 早期停止）に合わせる"]
}
*/
struct GradientBoostingConfig {
    std::size_t rounds{100};
    double learning_rate{0.05};
    std::size_t max_depth{3};
    std::size_t min_leaf{1};
    std::size_t patience{10};
};

/*
{
  "責務": { "RegressionTree": "1 本の回帰木。節は配列に並べ、根は先頭の節（添字 0）とする" },
  "フィールド": {
    "nodes": "節の配列。葉は value を、分岐は feature・threshold・left・right を使う。left/right は節の添字"
  },
  "補足": ["分岐は「特徴値 <= threshold」なら left、それ以外は right へ進む"]
}
*/
struct RegressionTree {
    struct Node {
        bool leaf{true};
        std::size_t feature{0};
        double threshold{0.0};
        std::size_t left{0};
        std::size_t right{0};
        double value{0.0};
    };
    std::vector<Node> nodes;

    /*
    {
      "責務": { "predict": "特徴ベクトルを根から葉まで辿り、葉の値を返す" },
      "引数": { "x": "固定特徴ベクトル。木が使う特徴の番号を含むこと" },
      "戻り値": { "value": "葉の値" },
      "エラー": { "std::invalid_argument": "節が空、または x が木の特徴番号より短い" }
    }
    */
    [[nodiscard]] double predict(const std::vector<double>& x) const;
};

/*
{
  "責務": { "GradientBoostingModel": "初期値・shrinkage・木の学習順を保持する加算モデル。予測は base + η Σ tree(x)" },
  "処理": [
    "木は学習した順に並べて保存し、予測も同じ順に足す",
    "保存形式はテキストで、hexfloat により値をビット単位で戻す"
  ],
  "フィールド": {
    "base_": "訓練 y の平均（初期値）",
    "learning_rate_": "各木の寄与を縮める係数 η",
    "feature_count_": "入力特徴の次元数。予測時に一致を確かめる",
    "trees_": "学習順の木の列"
  }
}
*/
class GradientBoostingModel final {
  public:
    /*
    {
      "責務": { "GradientBoostingModel": "学習済みの部品から加算モデルを作る" },
      "引数": {
        "base": "初期値",
        "learning_rate": "shrinkage η。(0, 1] であること",
        "feature_count": "特徴の次元数。1 以上であること",
        "trees": "学習順の木の列。木の特徴番号は feature_count 未満であること"
      },
      "エラー": { "std::invalid_argument": "η が範囲外、次元が 0、または木の特徴番号が次元以上" }
    }
    */
    GradientBoostingModel(double base, double learning_rate, std::size_t feature_count,
                          std::vector<RegressionTree> trees);

    /*
    {
      "責務": { "predict": "固定特徴ベクトルに対する加算予測を返す" },
      "処理": ["base から始め、木を学習順に η 倍して足す"],
      "引数": { "x": "固定特徴ベクトル。次元は feature_count と一致すること" },
      "戻り値": { "value": "予測値" },
      "エラー": { "std::invalid_argument": "x の次元が feature_count と一致しない" }
    }
    */
    [[nodiscard]] double predict(const std::vector<double>& x) const;

    /*
    {
      "責務": { "serialize": "モデルを学習順と shrinkage を含むテキストへ変換する" },
      "処理": [
        "1 行目に形式名と版、次に次元・η・初期値を書く",
        "木は学習順に、節ごとに 1 行で書く。実数は %a で書く"
      ],
      "戻り値": { "text": "モデルのテキスト表現" },
      "副作用": { "なし": "モデルは変更しない" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize": "serialize が作ったテキストからモデルを復元する" },
      "処理": [
        "形式名・版・件数を確かめ、節の添字と特徴番号の範囲を検査する",
        "実数は strtod で読み、%a の値をビット単位で戻す"
      ],
      "引数": { "text": "serialize の出力" },
      "戻り値": { "model": "復元したモデル" },
      "エラー": { "std::invalid_argument": "形式・件数・添字・範囲のいずれかが不正" }
    }
    */
    [[nodiscard]] static GradientBoostingModel deserialize(const std::string& text);

    /*
    {
      "責務": { "base": "初期値を返す" },
      "戻り値": { "base": "訓練 y の平均" }
    }
    */
    [[nodiscard]] double base() const;

    /*
    {
      "責務": { "learning_rate": "shrinkage η を返す" },
      "戻り値": { "learning_rate": "各木の寄与を縮める係数" }
    }
    */
    [[nodiscard]] double learning_rate() const;

    /*
    {
      "責務": { "feature_count": "入力特徴の次元数を返す" },
      "戻り値": { "feature_count": "特徴の次元数" }
    }
    */
    [[nodiscard]] std::size_t feature_count() const;

    /*
    {
      "責務": { "trees": "学習順の木の列を返す" },
      "戻り値": { "trees": "学習順の木の列" }
    }
    */
    [[nodiscard]] const std::vector<RegressionTree>& trees() const;

  private:
    double base_;
    double learning_rate_;
    std::size_t feature_count_;
    std::vector<RegressionTree> trees_;
};

/*
{
  "責務": { "GradientBoostingFit": "学習の結果（モデルと、ラウンドごとの誤差と停止理由）を保持する" },
  "フィールド": {
    "model": "学習したモデル。早期停止した場合は検証 MSE が最良だった木数までに切り詰めてある",
    "rounds_trained": "実際に学習したラウンド数（木の追加を試みた回数）",
    "trees_kept": "モデルに残した木の数",
    "stop_reason": "停止理由。rounds_exhausted（上限まで学習）または early_stopped（検証 MSE の改善が途絶えた）",
    "train_mse": "添字 k は木を k 本使ったときの訓練 MSE。添字 0 は初期値だけの MSE",
    "heldout_mse": "添字 k は木を k 本使ったときの検証 MSE。検証データが無い場合は空"
  }
}
*/
struct GradientBoostingFit {
    GradientBoostingModel model;
    std::size_t rounds_trained{0};
    std::size_t trees_kept{0};
    std::string stop_reason;
    std::vector<double> train_mse;
    std::vector<double> heldout_mse;
};

/*
{
  "責務": { "fit_gradient_boosting": "訓練 y の残差へ深さ制限の回帰木を逐次適合し、検証 MSE で早期停止する" },
  "処理": [
    "初期値を訓練 y の平均にし、各ラウンドで現在の残差 y − F に木を最小二乗で適合する",
    "木の寄与 η · tree(x) を訓練と検証の予測へ足し、MSE を記録する",
    "検証データがあれば最良の検証 MSE を更新し、patience 回改善しなければ止める。残す木は最良の木数まで",
    "分岐は特徴ごとに全ての区切りを調べ、二乗誤差の減少が最大の区切りを選ぶ。同点は先の特徴と小さい区切り"
  ],
  "引数": {
    "train_x": "訓練の特徴行列。空でないこと",
    "train_y": "訓練の目標値。train_x と同じ行数で有限値であること",
    "heldout_x": "検証の特徴行列。空なら早期停止しない。空でなければ次元は train_x と一致すること",
    "heldout_y": "検証の目標値。heldout_x と同じ行数",
    "config": "木数・η・深さ・葉の最小数・patience の設定"
  },
  "戻り値": { "fit": "学習結果" },
  "副作用": { "なし": "引数は変更しない。同じ入力なら同じ結果になる（乱数を使わない）" },
  "エラー": {
    "std::invalid_argument": "空の訓練データ、行数や次元の不一致、非有限値、η が (0, 1] 外、min_leaf か patience が 0"
  },
  "補足": ["訓練の残差は各ラウンドの前に更新する。分岐の減少量は Σ残差² の差に比例し、学習中の訓練 MSE は単調に下がる"]
}
*/
[[nodiscard]] GradientBoostingFit fit_gradient_boosting(const Matrix& train_x, const std::vector<double>& train_y,
                                                        const Matrix& heldout_x, const std::vector<double>& heldout_y,
                                                        const GradientBoostingConfig& config);

} // namespace kadoka::gradient_boosting
