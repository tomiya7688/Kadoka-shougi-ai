#pragma once

#include "kadoka/training/reference_trainer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::training {

/* {
  "責務": { "BatchGbtConfig": "非incremental学習器（勾配ブースティング木）の学習設定と再現用の識別子を保持する" },
  "フィールド": {
    "feature_count": "入力特徴量の数（1以上）",
    "num_trees": "木の最大数（1以上）",
    "max_depth": "木の最大の深さ（1以上）",
    "learning_rate": "各木を加える割合（0より大きく1以下の有限値）",
    "min_leaf_size": "葉に必要な最小の学習件数（1以上）",
    "early_stopping_rounds": "検証損失が改善しないまま続けてよい木の数（0で早期停止しない）",
    "config_hash": "学習設定の識別子（空不可）",
    "dataset_version": "学習に使ったdatasetの版"
  },
  "補足": ["学習は乱数を使わず、同じ設定・同じデータなら結果が一致する"]
} */
struct BatchGbtConfig {
    std::size_t feature_count = 0;
    std::size_t num_trees = 0;
    std::size_t max_depth = 0;
    double learning_rate = 0.0;
    std::size_t min_leaf_size = 0;
    std::size_t early_stopping_rounds = 0;
    std::string config_hash;
    std::string dataset_version;
};

/* {
  "責務": { "BatchGbtFitReport": "fitの結果（使った木の数と平均二乗誤差）を保持する" },
  "フィールド": {
    "trees_used": "残した木の数（早期停止後の数）",
    "train_mse": "学習データに対する平均二乗誤差",
    "has_validation": "検証データを使ったかどうか",
    "valid_mse": "検証データに対する平均二乗誤差（has_validationが偽のときは0）"
  }
} */
struct BatchGbtFitReport {
    std::size_t trees_used = 0;
    double train_mse = 0.0;
    bool has_validation = false;
    double valid_mse = 0.0;
};

/* {
  "責務": { "BatchGbtTreeNode": "木の1ノードを保持する。葉は value を持ち、内部ノードは分岐条件を持つ" },
  "フィールド": {
    "is_leaf": "葉かどうか",
    "feature": "分岐に使う特徴量の番号（内部ノードのみ）",
    "threshold": "この値以下なら左の子へ進む（内部ノードのみ）",
    "left": "左の子の位置（内部ノードのみ）",
    "right": "右の子の位置（内部ノードのみ）",
    "value": "葉の値（残差の平均）"
  }
} */
struct BatchGbtTreeNode {
    bool is_leaf = true;
    std::size_t feature = 0;
    double threshold = 0.0;
    std::size_t left = 0;
    std::size_t right = 0;
    double value = 0.0;
};

/* {
  "責務": { "BatchGbtTree": "1本の木をノードの列として保持する。先頭が根" }
} */
using BatchGbtTree = std::vector<BatchGbtTreeNode>;

/* {
  "責務": { "BatchGbtLearner": "学習データをまとめて当てはめる、勾配ブースティング木の非incremental学習器を提供する" },
  "フィールド": {
    "config_": "学習設定",
    "base_": "全学習データの目的値の平均（初期予測）",
    "trees_": "学習済みの木の列（各木は葉の値を持ち、learning_rate を掛けて加える）",
    "fitted_": "fitが完了しているかどうか"
  },
  "処理": [
    "設定を検査する",
    "初期予測を平均値にする",
    "各木について残差（目的値 - 現在の予測）を最も誤差を減らす分岐で二分する",
    "木を learning_rate 付きで加え、検証損失で早期停止する",
    "残す木の数を決めて状態を確定する"
  ],
  "補足": [
    "fitは毎回モデルを作り直す（非incremental）",
    "局所的な更新は行わず、全件の当てはめだけを行う",
    "分岐の候補は値の順に全件を走査する厳密探索で、乱数を使わない"
  ]
} */
class BatchGbtLearner {
  public:
    /* {
      "責務": { "BatchGbtLearner": "設定を検査し、未学習の状態で作る" },
      "引数": { "config": "学習設定" },
      "エラー": { "invalid_argument": "特徴量の数・木の数・深さ・葉の最小件数が0、学習率が範囲外、設定の識別子が空の場合" }
    } */
    explicit BatchGbtLearner(BatchGbtConfig config);

    /* {
      "責務": { "fit": "学習データを全件まとめて当てはめ、必要なら検証データで木の数を決める" },
      "処理": [
        "学習データと検証データの形を検査する",
        "初期予測と各件の予測を用意する",
        "木を num_trees まで作り、各木の後に検証損失を計算する",
        "検証損失が改善しないまま early_stopping_rounds を超えたら止める",
        "最良の木の数まで木を残し、状態を確定する"
      ],
      "引数": {
        "train": "学習データ（空不可）",
        "validation": "検証データ（空なら早期停止せず全ての木を残す）"
      },
      "戻り値": { "report": "使った木の数と平均二乗誤差" },
      "副作用": { "状態": "以前の学習結果を捨て、新しい木の列で置き換える" },
      "エラー": { "invalid_argument": "データが空、特徴量の数が一致しない、値が有限でない場合" }
    } */
    BatchGbtFitReport fit(const std::vector<TrainingExample>& train, const std::vector<TrainingExample>& validation);

    /* {
      "責務": { "predict": "学習済みの木の和で予測値を返す" },
      "引数": { "features": "入力特徴量（学習時の特徴量の数と一致すること）" },
      "戻り値": { "prediction": "初期予測と全ての木の寄与（learning_rate 付き）の和" },
      "エラー": {
        "runtime_error": "fitを呼ぶ前に使った場合",
        "invalid_argument": "特徴量の数が一致しない場合"
      }
    } */
    double predict(const std::vector<double>& features) const;

    /* {
      "責務": { "tree_count": "学習済みの木の数を返す" },
      "戻り値": { "count": "残している木の数（未学習なら0）" }
    } */
    std::size_t tree_count() const;

  private:
    /* {
      "責務": { "tree_predict": "1本の木で特徴量の寄与（葉の値）を返す" },
      "引数": { "tree": "木（先頭が根）", "features": "入力特徴量" },
      "戻り値": { "value": "到達した葉の値" }
    } */
    static double tree_predict(const BatchGbtTree& tree, const std::vector<double>& features);

    BatchGbtConfig config_;
    double base_ = 0.0;
    std::vector<BatchGbtTree> trees_;
    bool fitted_ = false;
};

} /* namespace kadoka::training */
