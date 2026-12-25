#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::decision_tree {

/*
{
  "責務": { "TreeParams": "CART 回帰木の学習上限を保持する" },
  "フィールド": {
    "max_depth": "木の深さの上限。既定 8 は Issue #476 の仕様値（最大 256 葉で、学習データの量に対して木を大きくしすぎないための上限）",
    "min_samples_leaf": "葉の最小件数。既定 32 は Issue #476 の仕様値（葉の件数が少なすぎると予測が不安定になるため下限を置く）"
  },
  "補足": ["既定値は暫定 preset。検証データで選んだ値は学習結果と一緒に記録する（#476）"]
}
*/
struct TreeParams {
    int max_depth{8};
    int min_samples_leaf{32};
};

/*
{
  "責務": { "Dataset": "学習・検証に使う行の集まりを保持する" },
  "フィールド": {
    "features": "行ごとの特徴ベクトル。全行の長さは同じで、欠損は NaN で表す",
    "targets": "手番視点の勝敗期待値 y ∈ [-1, 1]（有限値のみ）",
    "groups": "行が属する対局 ID。train と heldout の分割単位（対局単位で分ける）"
  },
  "補足": ["features・targets・groups の件数は一致する必要がある"]
}
*/
struct Dataset {
    std::vector<std::vector<double>> features;
    std::vector<double> targets;
    std::vector<std::uint32_t> groups;
};

/*
{
  "責務": { "DecisionTree": "CART の回帰木を配列（閾値・左右 index・葉値）で保持し、予測と保存を行う" },
  "処理": [
    "fit で行の部分集合から分散の減少が最大の分岐を再帰的に選ぶ",
    "predict で根から葉まで分岐をたどり、葉の値を返す",
    "serialize と parse で配列形式のテキストを相互変換する"
  ],
  "フィールド": {
    "feature_": "分岐に使う特徴の index。葉は -1",
    "threshold_": "分岐の閾値。x <= 閾値 を左へ送る",
    "left_": "左の子の node index。葉は -1",
    "right_": "右の子の node index。葉は -1",
    "value_": "葉の予測値。内部ノードは子の平均（参考値）",
    "missing_left_": "欠損（NaN）を左へ送るなら 1、右なら 0",
    "feature_count_": "学習と予測で期待する特徴の件数"
  },
  "補足": [
    "定数特徴は分岐候補にならない。欠損は学習時に件数の多い側へ送る",
    "木はルートを node 0 とし、子は親より後ろの index に置く"
  ]
}
*/
class DecisionTree {
  public:
    /*
    {
      "責務": { "fit": "行の部分集合から CART 回帰木を学習する" },
      "処理": [
        "分岐候補は各特徴の有限値の隣接中点とし、欠損行は件数の多い側へ送る",
        "分散の減少（平方和の利得）が最大の分岐を選び、同点は特徴番号と閾値の小さい方を選ぶ",
        "深さが max_depth に達するか、件数が 2 * min_samples_leaf 未満なら葉にする"
      ],
      "引数": {
        "data": "学習に使うデータ",
        "rows": "学習に使う行の index（重複不可）",
        "params": "木の深さと葉の最小件数"
      },
      "戻り値": { "tree": "学習済みの木" },
      "副作用": { "なし": "data と rows は変更しない" },
      "エラー": { "std::invalid_argument": "行が空・index が範囲外・件数の不一致・目標値が [-1,1] の外、または params が不正" }
    }
    */
    [[nodiscard]] static DecisionTree fit(const Dataset& data, std::span<const std::size_t> rows,
                                          const TreeParams& params);

    /*
    {
      "責務": { "predict": "特徴ベクトルから葉の予測値を返す" },
      "処理": ["根から葉まで、閾値と欠損の向きに従って分岐をたどる"],
      "引数": { "features": "特徴ベクトル（学習時と同じ件数）" },
      "戻り値": { "value": "葉の予測値 [-1, 1]" },
      "エラー": { "std::logic_error": "木が空", "std::invalid_argument": "特徴の件数が一致しない" }
    }
    */
    [[nodiscard]] double predict(std::span<const double> features) const;

    /*
    {
      "責務": { "feature_count": "学習と予測で期待する特徴の件数を返す" },
      "戻り値": { "count": "特徴の件数。空の木は 0" }
    }
    */
    [[nodiscard]] std::size_t feature_count() const noexcept;

    /*
    {
      "責務": { "node_count": "木のノード数（葉と内部ノードの合計）を返す" },
      "戻り値": { "count": "ノード数" }
    }
    */
    [[nodiscard]] std::size_t node_count() const noexcept;

    /*
    {
      "責務": { "serialize": "木を配列形式のテキストにする（同じ木は同じテキストになる）" },
      "処理": ["1 行目に形式名、2 行目に特徴数、3 行目にノード数を書く", "以降は 1 ノード 1 行で feature・threshold・left・right・missing_left・value を書く"],
      "戻り値": { "text": "保存用のテキスト。数値は 17 桁で書く" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "parse": "serialize の出力から木を復元する" },
      "処理": [
        "形式名・件数・配列の範囲を検証する",
        "子の index が親より後ろで範囲内か、葉の値が [-1,1] かを確かめる"
      ],
      "引数": { "text": "serialize の出力" },
      "戻り値": { "tree": "復元した木" },
      "エラー": { "std::invalid_argument": "形式・件数・参照・値が不正" }
    }
    */
    [[nodiscard]] static DecisionTree parse(const std::string& text);

  private:
    /*
    {
      "責務": { "build": "行の部分集合から再帰的にノードを作り、そのノード index を返す" },
      "引数": {
        "data": "学習データ",
        "rows": "このノードに属する行",
        "depth": "このノードの深さ",
        "params": "学習の上限"
      },
      "戻り値": { "index": "作ったノードの index" }
    }
    */
    std::size_t build(const Dataset& data, std::vector<std::size_t>& rows, int depth, const TreeParams& params);

    std::vector<int> feature_;
    std::vector<double> threshold_;
    std::vector<int> left_;
    std::vector<int> right_;
    std::vector<double> value_;
    std::vector<std::uint8_t> missing_left_;
    std::size_t feature_count_{0};
};

/*
{
  "責務": { "ValidationResult": "検証データで選んだ木と、その設定と誤差を保持する" },
  "フィールド": {
    "tree": "選ばれた木",
    "params": "選ばれた深さと葉の最小件数",
    "heldout_mse": "検証データの平均二乗誤差"
  }
}
*/
struct ValidationResult {
    DecisionTree tree;
    TreeParams params;
    double heldout_mse{0.0};
};

/*
{
  "責務": { "mean_squared_error": "木の予測と目標値の平均二乗誤差を検証データで求める" },
  "処理": ["各行を予測して目標値との差の二乗を平均する"],
  "引数": { "tree": "評価する木", "data": "検証データ（1 行以上）" },
  "戻り値": { "mse": "平均二乗誤差" },
  "エラー": { "std::invalid_argument": "データが空、または件数が一致しない" }
}
*/
[[nodiscard]] double mean_squared_error(const DecisionTree& tree, const Dataset& data);

/*
{
  "責務": { "fit_with_validation": "候補の深さ・葉の最小件数ごとに学習し、検証誤差が最小の木を選ぶ" },
  "処理": [
    "候補を順に学習し、検証データの平均二乗誤差を求める",
    "誤差が最小の候補を選ぶ。同点は候補の並び順で先の方を選ぶ"
  ],
  "引数": {
    "train": "学習データ（全行を使う）",
    "heldout": "検証データ（対局単位で train と分けたもの）",
    "grid": "候補の深さ・葉の最小件数の並び（1 件以上）"
  },
  "戻り値": { "result": "選ばれた木・設定・検証誤差" },
  "エラー": { "std::invalid_argument": "grid が空、または学習・検証データが不正" }
}
*/
[[nodiscard]] ValidationResult fit_with_validation(const Dataset& train, const Dataset& heldout,
                                                   std::span<const TreeParams> grid);

} // namespace kadoka::shogi::decision_tree
