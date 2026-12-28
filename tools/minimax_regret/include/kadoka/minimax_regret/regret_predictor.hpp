#pragma once

/* {
  "責務": {
    "RegretPredictor": "候補手と場合の特徴から実現後悔を予測する線形（リッジ）回帰の学習器。全探索の後悔を近似する学習の入口"
  },
  "依存": [
    "kadoka_shogi_minimax_regret（RegretMatrix）"
  ]
} */

#include "kadoka/minimax_regret/minimax_regret.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::minimax_regret {

/* {
  "責務": {
    "RegretSample": "1組の学習データ（特徴の列と、対局後に実現した後悔）を保持する"
  },
  "フィールド": {
    "features": "特徴の列（有限値）",
    "realized_regret": "実現した後悔（有限値）"
  }
} */
struct RegretSample {
    std::vector<double> features;
    double realized_regret = 0.0;
};

/* {
  "責務": {
    "regret_features": "候補手と場合から、予測器の特徴（評価値・後知恵最善・場合の確率）を作る"
  },
  "処理": [
    "候補手の評価値を取り出す",
    "場合の後知恵最善を求める",
    "場合の確率を加えて並べる"
  ],
  "引数": {
    "matrix": "評価行列",
    "candidate": "候補手の添字",
    "scenario": "場合の添字"
  },
  "戻り値": {
    "features": "特徴の列（評価値・後知恵最善・確率の順）"
  },
  "副作用": [],
  "エラー": [
    "評価値または後知恵最善が欠損なら invalid_argument、添字が範囲外なら out_of_range"
  ]
} */
std::vector<double> regret_features(const RegretMatrix& matrix, std::size_t candidate, std::size_t scenario);

/* {
  "責務": {
    "RegretPredictor": "特徴から実現後悔を線形に予測する。切片は罰則の対象外とする"
  },
  "処理": [
    "fit で正規方程式を作り、ガウスの消去法で重みを求める",
    "predict で切片と内積を返す"
  ],
  "フィールド": {
    "ridge_penalty_": "重みへの罰則の強さ（0以上の有限値）",
    "feature_count_": "学習時の特徴の数",
    "weights_": "切片と特徴の重み（先頭が切片）"
  }
} */
class RegretPredictor {
  public:
    /* {
      "責務": {
        "RegretPredictor": "罰則の強さを指定して、未学習の予測器を作る"
      },
      "処理": [
        "罰則が0以上の有限値かを検証する",
        "未学習の状態で保存する"
      ],
      "引数": {
        "ridge_penalty": "重みへの罰則の強さ（0以上の有限値）"
      },
      "戻り値": {
        "predictor": "作った予測器"
      },
      "副作用": [],
      "エラー": [
        "罰則が負または非有限ならinvalid_argument"
      ]
    } */
    explicit RegretPredictor(double ridge_penalty);

    /* {
      "責務": {
        "fit": "学習データから切片と特徴の重みを求める"
      },
      "処理": [
        "件数が1以上で特徴の数が揃っているかを検証する",
        "値が有限かを検証する",
        "正規方程式を組み、罰則を重みの対角へ加える",
        "ガウスの消去法で解き、重みを保存する"
      ],
      "引数": {
        "samples": "学習データの列"
      },
      "戻り値": [],
      "副作用": [
        "重みと特徴の数を書き換える"
      ],
      "エラー": [
        "不正な入力は invalid_argument、解けない（特異）場合は runtime_error"
      ]
    } */
    void fit(std::span<const RegretSample> samples);

    /* {
      "責務": {
        "predict": "特徴から予測の後悔を返す"
      },
      "処理": [
        "学習済みかを確かめる",
        "特徴の数と有限性を検証する",
        "切片と内積を返す"
      ],
      "引数": {
        "features": "予測に使う特徴の列"
      },
      "戻り値": {
        "predicted": "予測の後悔"
      },
      "副作用": [],
      "エラー": [
        "未学習は logic_error、特徴の数の不一致や非有限は invalid_argument"
      ]
    } */
    [[nodiscard]] double predict(std::span<const double> features) const;

    /* {
      "責務": {
        "fitted": "学習済みかを返す"
      },
      "戻り値": {
        "fitted": "学習済みなら true"
      }
    } */
    [[nodiscard]] bool fitted() const noexcept;

    /* {
      "責務": {
        "feature_count": "学習時の特徴の数を返す"
      },
      "戻り値": {
        "count": "特徴の数（未学習なら0）"
      }
    } */
    [[nodiscard]] std::size_t feature_count() const noexcept;

    /* {
      "責務": {
        "weights": "切片と特徴の重みを返す（先頭が切片）"
      },
      "戻り値": {
        "weights": "切片と重みへの参照"
      }
    } */
    [[nodiscard]] const std::vector<double>& weights() const noexcept;

  private:
    double ridge_penalty_;
    std::size_t feature_count_ = 0;
    std::vector<double> weights_;
};

} // namespace kadoka::minimax_regret
