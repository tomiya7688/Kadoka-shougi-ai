#pragma once

#include "kadoka/svm/svm_model.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::svm {

/*
{
  "責務": { "LinearClassifierPreset": "線形 SVM（勝敗の分類）の学習設定を保持する。値はすべて暫定 preset である（#479）" },
  "フィールド": {
    "lambda": "L2 正則化の係数。目的関数は lambda/2 |w|^2 + 平均 hinge 損失。既定 1e-3 は標準化後の特徴 95 次元に対する暫定値で、比較の結果を見て見直す（#479）",
    "margin": "hinge 損失のマージン。既定 1 は SVM の標準的な値で、正例・負例の判定境界から 1 以上離れると損失 0 になる（#479）",
    "epochs": "全サンプルを処理する回数。固定回数で止めるため、学習の計算量は行数 × epochs で決まる（暫定 preset、#479）",
    "seed": "サンプルの処理順を決める乱数の種。同じ値なら同じ学習結果になる（暫定 preset、#479）",
    "max_train_rows": "学習に入れる最大行数。超える入力はエラーにする。SVR の上限と揃える（暫定 preset、#479）"
  },
  "補足": ["線形判別の更新規則は Pegasos（Shalev-Shwartz ら 2011）に従う。bias は正則化しない（#479）"]
}
*/
struct LinearClassifierPreset {
    double lambda{1e-3};
    double margin{1.0};
    std::uint32_t epochs{20};
    std::uint64_t seed{1};
    std::size_t max_train_rows{2000};
};

/*
{
  "責務": { "LinearClassifierReport": "線形判別の学習の経過を記録する" },
  "フィールド": {
    "epochs_run": "実行した全サンプル走査の回数。preset の epochs と同じ",
    "updates": "マージン違反で重みを更新した回数",
    "train_rows": "学習に使った行数",
    "positive_rows": "正例（勝ち）の行数",
    "negative_rows": "負例（負け）の行数"
  }
}
*/
struct LinearClassifierReport {
    std::uint32_t epochs_run{0};
    std::size_t updates{0};
    std::size_t train_rows{0};
    std::size_t positive_rows{0};
    std::size_t negative_rows{0};
};

/*
{
  "責務": { "LinearSvmClassifier": "学習済みの線形判別器を保持し、標準化した特徴から判別値を推論する" },
  "処理": ["判別値は bias + w・z を返す。z は standardizer で標準化した特徴。正なら勝ち側と判定する"],
  "フィールド": {
    "standardizer": "学習データだけで fit した標準化器",
    "weights": "標準化空間での重み。定数列の重みは 0 のまま（#479）",
    "bias": "切片。正則化しない（#479）"
  },
  "補足": ["学習後は値を変えない。対局中の checkpoint は固定する（#479）"]
}
*/
struct LinearSvmClassifier {
    FeatureStandardizer standardizer{};
    std::vector<double> weights{};
    double bias{0.0};

    /*
    {
      "責務": { "decision_value": "生の特徴量から判別値を返す。正なら勝ち側、負なら負け側" },
      "引数": { "raw_features": "標準化前の特徴量。次元は fit 時と同じこと" },
      "戻り値": { "value": "判別値。符号が判定、絶対値が判定境界からの距離の目安" },
      "エラー": { "std::invalid_argument": "次元が標準化器や重みと合わないとき" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] double decision_value(const std::vector<double>& raw_features) const;

    /*
    {
      "責務": { "inference_terms": "1 回の推論で行う乗算の概数を返す。推論コストの指標" },
      "戻り値": { "terms": "次元数。線形なので support vector は持たない" }
    }
    */
    [[nodiscard]] std::size_t inference_terms() const noexcept;
};

/*
{
  "責務": { "train_linear_svm": "学習行だけで標準化器を fit し、Pegasos で線形 SVM の重みを学習する" },
  "処理": [
    "標準化器は rows だけで fit し、検証・対局データの統計は使わない",
    "各 epoch で seed から決まる Fisher-Yates の順にサンプルを処理する",
    "t 回目の更新で学習率 eta = 1/(lambda t) を使い、重みを (1 - eta lambda) 倍に縮めてから、y(w・z + b) < margin の行で w += eta y z、b += eta y とする",
    "更新後に |w| が 1/sqrt(lambda) を超えたら、その半径へ射影する（Pegasos の射影段階）",
    "epochs 回の走査で止める。収束判定は行わず、計算量を固定する"
  ],
  "引数": {
    "rows": "特徴量の行。各行の次元は同じで有限であること",
    "labels": "各行のラベル。+1 は勝ち、-1 は負け。正と負の両方を含むこと",
    "preset": "学習設定",
    "report": "経過を書き込む先。空でもよい"
  },
  "戻り値": { "classifier": "学習済みの線形判別器" },
  "副作用": { "状態": "report が空でなければ経過を書き込む" },
  "エラー": {
    "std::invalid_argument": "行・ラベルが空または不一致、ラベルが +1 と -1 以外、正負のどちらかが無い、lambda や margin が正の有限値でない、epochs が 0、行数が max_train_rows を超える、値が有限でないとき"
  },
  "補足": [
    "学習の計算量は 行数 × 次元数 × epochs（#479）",
    "学習データの自己生成・外部棋譜の取り込みは本関数の外で行う（#473、#205）",
    "手番視点の統一と勝敗ラベルの作成は呼び出し側の責務（#479）"
  ]
}
*/
LinearSvmClassifier train_linear_svm(const std::vector<std::vector<double>>& rows, const std::vector<int>& labels,
                                     const LinearClassifierPreset& preset, LinearClassifierReport* report = nullptr);

/*
{
  "責務": { "mean_hinge_loss": "判別器の平均 hinge 損失を返す。学習の目的関数の経験損失部分の確認に使う" },
  "引数": {
    "classifier": "評価する判別器",
    "rows": "特徴量の行",
    "labels": "各行のラベル（+1 または -1）",
    "margin": "hinge のマージン。正の有限値であること"
  },
  "戻り値": { "loss": "平均 max(0, margin - y f(x)) の値" },
  "エラー": { "std::invalid_argument": "行が空、行数とラベル数が不一致、ラベルが +1 と -1 以外、margin が不正のとき" }
}
*/
double mean_hinge_loss(const LinearSvmClassifier& classifier, const std::vector<std::vector<double>>& rows,
                       const std::vector<int>& labels, double margin);

} // namespace kadoka::shogi::svm
