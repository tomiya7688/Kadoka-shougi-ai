#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::random_forest {

/*
{
  "責務": { "kRandomForestSchemaVersion": "保存形式のバージョン。読み込み時に一致を確認する" },
  "補足": [
    "保存形式を変えた場合は、この値を上げる",
    "読み込みは同じバージョンだけを受け付ける"
  ]
}
*/
inline constexpr std::uint32_t kRandomForestSchemaVersion = 1;

/*
{
  "責務": { "RandomForestParams": "学習に使う木の数・深さ・分割条件・seed を保持する" },
  "フィールド": {
    "trees": "木の本数。0 は不正",
    "max_depth": "木の最大深さ。0 なら根だけの木（平均値の葉）になる",
    "min_samples_split": "この件数未満のノードは分割しない。2 以上であること。既定値 2 は仮の値（#477）",
    "seed": "乱数の種。同じ種・同じデータなら同じ森になる。既定値 1 は仮の値（#477）"
  },
  "補足": [
    "既定値のうち trees=64, max_depth=8 は Issue #477 の v1 仕様による",
    "各 split で特徴の floor(sqrt(特徴数)) 個（1 以上）を無作為に選ぶ"
  ]
}
*/
struct RandomForestParams {
    std::size_t trees{64};
    std::size_t max_depth{8};
    std::size_t min_samples_split{2}; // 仮の値（#477）: 本文に根拠なし。標準的な CART の既定値を置いた
    std::uint64_t seed{1}; // 仮の値（#477）: 本文に根拠なし。固定 seed の代表値として置いた
};

/*
{
  "責務": { "TrainingSet": "行ごとの特徴・目的値・対局識別子を保持する学習データ" },
  "フィールド": {
    "feature_count": "1 行あたりの特徴数",
    "features": "特徴の値。行優先で、行数 × feature_count 個であること",
    "targets": "行ごとの目的値（有限値）",
    "group_ids": "行ごとの対局識別子。bootstrap は対局単位で抽出する"
  },
  "補足": [
    "同じ group_id の行は、同じ木の標本に必ず同時に入る",
    "train と heldout の分割は呼び出し側が対局単位で行う"
  ]
}
*/
struct TrainingSet {
    std::size_t feature_count{0};
    std::vector<double> features{};
    std::vector<double> targets{};
    std::vector<std::uint64_t> group_ids{};

    /*
    {
      "責務": { "row_count": "学習データの行数を返す" },
      "処理": ["目的値の個数を行数とする"],
      "戻り値": { "count": "行数" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] std::size_t row_count() const noexcept;
};

/*
{
  "責務": { "TreeNode": "木の1ノードを配列の要素として保持する。葉と分割ノードの両方を表す" },
  "フィールド": {
    "is_leaf": "葉なら true。葉の予測値は value",
    "feature": "分割に使う特徴の添字",
    "threshold": "分割の閾値。feature の値が threshold 以下なら left へ進む",
    "left": "左の子の添字（森の配列内）",
    "right": "右の子の添字（森の配列内）",
    "value": "そのノードに届いた学習標本の目的値の平均"
  },
  "補足": [
    "子の添字は親より大きい。これにより予測の走査が必ず終わる",
    "分割ノードの value は診断用で、予測には使わない"
  ]
}
*/
struct TreeNode {
    bool is_leaf{true};
    std::uint32_t feature{0};
    double threshold{0.0};
    std::uint32_t left{0};
    std::uint32_t right{0};
    double value{0.0};
};

/*
{
  "責務": { "Prediction": "森の予測の平均と、木ごとの予測のばらつき（診断用）を保持する" },
  "フィールド": {
    "mean": "全木の予測値の平均。着手の評価に使う",
    "variance": "全木の予測値の母分散。0 以上。診断のみに使い、評価には使わない"
  }
}
*/
struct Prediction {
    double mean{0.0};
    double variance{0.0};
};

/*
{
  "責務": { "RandomForest": "連結配列に保存した回帰木の森を保持し、平均予測を返す" },
  "フィールド": {
    "feature_count_": "予測に必要な特徴数",
    "nodes_": "全木のノードを連結した配列",
    "roots_": "各木の根の添字。木の本数と同じ個数"
  },
  "処理": [
    "学習は bootstrap（対局単位）・特徴部分抽出・分散減少の CART で木を作る",
    "予測は各木の葉の値の平均と母分散を返す"
  ],
  "補足": [
    "森の外から状態を書き換える操作は持たない"
  ]
}
*/
class RandomForest {
  public:
    /*
    {
      "責務": { "train": "学習データから森を作る" },
      "処理": [
        "入力と設定を検証する",
        "seed から木ごとの乱数の種を順に作る",
        "各木は対局単位の bootstrap 標本で学習する"
      ],
      "引数": {
        "data": "学習データ",
        "params": "学習の設定"
      },
      "戻り値": { "forest": "学習した森" },
      "副作用": { "状態": "なし。乱数は内部で作り直す" },
      "エラー": { "std::invalid_argument": "行数・特徴数・木の本数・分割の下限・有限性のいずれかが不正なとき" }
    }
    */
    [[nodiscard]] static RandomForest train(const TrainingSet& data, const RandomForestParams& params);

    /*
    {
      "責務": { "from_parts": "保存された配列から森を復元し、構造を検証する" },
      "処理": [
        "根と子の添字が範囲内で、子が親より大きいことを確かめる",
        "分割の特徴添字と値の有限性を確かめる"
      ],
      "引数": {
        "feature_count": "特徴数",
        "nodes": "全木のノード配列",
        "roots": "各木の根の添字"
      },
      "戻り値": { "forest": "復元した森" },
      "エラー": { "std::invalid_argument": "構造が不正なとき" }
    }
    */
    [[nodiscard]] static RandomForest from_parts(std::size_t feature_count, std::vector<TreeNode> nodes,
                                                 std::vector<std::uint32_t> roots);

    /*
    {
      "責務": { "predict": "1つの局面の特徴から、森の平均予測と母分散を返す" },
      "処理": [
        "各木の根から葉まで閾値で進む",
        "葉の値の平均と母分散を求める"
      ],
      "引数": { "features": "特徴の値。feature_count と同じ個数" },
      "戻り値": { "prediction": "平均と母分散" },
      "副作用": { "状態": "なし" },
      "エラー": { "std::invalid_argument": "特徴数が違う、または値が有限でないとき" }
    }
    */
    [[nodiscard]] Prediction predict(std::span<const double> features) const;

    /*
    {
      "責務": { "feature_count": "予測に必要な特徴数を返す" },
      "戻り値": { "count": "特徴数" }
    }
    */
    [[nodiscard]] std::size_t feature_count() const noexcept;

    /*
    {
      "責務": { "tree_count": "森の木の本数を返す" },
      "戻り値": { "count": "木の本数" }
    }
    */
    [[nodiscard]] std::size_t tree_count() const noexcept;

    /*
    {
      "責務": { "nodes": "全木のノード配列を読み取り専用で返す" },
      "戻り値": { "nodes": "連結したノード配列" }
    }
    */
    [[nodiscard]] const std::vector<TreeNode>& nodes() const noexcept;

    /*
    {
      "責務": { "roots": "各木の根の添字を読み取り専用で返す" },
      "戻り値": { "roots": "木ごとの根の添字" }
    }
    */
    [[nodiscard]] const std::vector<std::uint32_t>& roots() const noexcept;

  private:
    /*
    {
      "責務": { "RandomForest": "検証済みの部品から森を作る" },
      "引数": {
        "feature_count": "特徴数",
        "nodes": "全木のノード配列",
        "roots": "各木の根の添字"
      },
      "副作用": { "状態": "メンバーを設定する" }
    }
    */
    RandomForest(std::size_t feature_count, std::vector<TreeNode> nodes, std::vector<std::uint32_t> roots);

    std::size_t feature_count_{0};
    std::vector<TreeNode> nodes_{};
    std::vector<std::uint32_t> roots_{};
};

/*
{
  "責務": { "serialize_random_forest": "森をバージョン付きテキストへ変換する" },
  "処理": [
    "バージョン・特徴数・根の一覧・ノードを行形式で出力する",
    "実数は往復で同じ値に戻る桁数で書く"
  ],
  "引数": { "forest": "直列化する森" },
  "戻り値": { "text": "UTF-8 のテキスト" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] std::string serialize_random_forest(const RandomForest& forest);

/*
{
  "責務": { "deserialize_random_forest": "バージョン付きテキストから森を復元する" },
  "処理": [
    "バージョンと各項目の見出しを確かめる",
    "ノードを読み、RandomForest::from_parts で構造を検証する"
  ],
  "引数": { "text": "serialize_random_forest の出力" },
  "戻り値": { "forest": "復元した森" },
  "エラー": { "std::invalid_argument": "バージョンの違い、形式の不正、構造の不正のとき" }
}
*/
[[nodiscard]] RandomForest deserialize_random_forest(std::string_view text);

} // namespace kadoka::shogi::random_forest
