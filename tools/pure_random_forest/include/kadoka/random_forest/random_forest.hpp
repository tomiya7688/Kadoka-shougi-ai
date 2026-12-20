#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::random_forest {

// 特徴の個数。盤上の駒（手番側・相手側の各14種）と持ち駒（各7種）の枚数（Issue #477、CART 共通特徴 v1）
inline constexpr std::size_t kFeatureCount = 42;

// 特徴ベクトル。添字の対応は extract_features の説明を見る
using FeatureVector = std::array<double, kFeatureCount>;

/*
{
  "責務": { "TrainingSample": "学習データ1件（局面の特徴、教師値、対局の識別子）を保持する" },
  "フィールド": {
    "game_id": "対局の識別子。bootstrap と train/heldout の分割は対局単位で行う",
    "features": "局面の特徴ベクトル（手番側視点）",
    "target": "教師値。手番側から見た勝敗期待値 [-1,1]（決着は勝ち +1・負け -1。未決着は最終局面の駒得で代用する）"
  }
}
*/
struct TrainingSample {
    std::uint64_t game_id{0};
    FeatureVector features{};
    double target{0.0};
};

/*
{
  "責務": { "ForestNode": "連結配列に並べた木の1節点を保持する" },
  "フィールド": {
    "feature": "分岐に使う特徴の添字。葉なら -1",
    "threshold": "分岐のしきい値。特徴値がこれ以下なら左へ進む",
    "left": "左の子の添字（連結配列内）。葉なら -1",
    "right": "右の子の添字（連結配列内）。葉なら -1",
    "value": "葉の予測値（その葉に属した教師値の平均）"
  },
  "補足": ["全ての木の節点を1つの配列に連結して保存する（Issue #477 の木配列の連結保存）"]
}
*/
struct ForestNode {
    std::int32_t feature{-1};
    double threshold{0.0};
    std::int32_t left{-1};
    std::int32_t right{-1};
    double value{0.0};
};

/*
{
  "責務": { "ForestPrediction": "全木の予測の平均と分散を保持する" },
  "フィールド": {
    "mean": "全木の予測値の平均。これを手の評価に使う",
    "variance": "全木の予測値の分散。診断のみに使い、手の選択には使わない"
  }
}
*/
struct ForestPrediction {
    double mean{0.0};
    double variance{0.0};
};

/*
{
  "責務": { "ForestTrainOptions": "Random Forest の学習設定を保持する" },
  "フィールド": {
    "seed": "bootstrap・特徴抽出の乱数の種。同じ seed と同じ学習データなら同じ森になる",
    "trees": "木の本数（Issue #477 の v1 は 64）",
    "max_depth": "木の深さ上限（Issue #477 の v1 は 8）",
    "min_leaf": "葉に残す最小件数。分割後の両側がこれ以上になる分割だけを許す（暫定 #477）"
  }
}
*/
struct ForestTrainOptions {
    std::uint64_t seed{1};
    std::size_t trees{64};
    std::size_t max_depth{8};
    std::size_t min_leaf{2};
};

/*
{
  "責務": { "RandomForest": "連結配列に保存した回帰木の森を保持し、平均予測を返す" },
  "フィールド": {
    "nodes_": "全木の節点を連結した配列",
    "roots_": "各木の根の添字（nodes_ 内）"
  },
  "処理": [
    "予測時は各木を根から葉まで辿り、木ごとの予測値を得る",
    "木ごとの予測値の平均と分散を返す"
  ],
  "補足": ["学習後は変更しない（対局中の checkpoint 固定）。木が 1 本も無い森は作れない"]
}
*/
class RandomForest {
  public:
    // {
    //   責務: [RandomForest: 連結配列と根の添字から森を作る],
    //   引数: [nodes: 全木の節点を連結した配列] [roots: 各木の根の添字],
    //   戻り値: [forest: 作った森],
    //   副作用: [なし],
    //   エラー: [根が無い、または添字が配列の範囲外なら std::invalid_argument]
    // }
    RandomForest(std::vector<ForestNode> nodes, std::vector<std::size_t> roots);

    // {
    //   責務: [predict: 特徴ベクトルに対する全木の平均と分散を返す],
    //   処理: [1: 各木の根から葉まで分岐を辿る 2: 葉の値を集める 3: 平均と分散を求める],
    //   引数: [features: 特徴ベクトル],
    //   戻り値: [prediction: 平均と分散],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] ForestPrediction predict(const FeatureVector& features) const;

    // {
    //   責務: [tree_count: 木の本数を返す],
    //   戻り値: [count: 木の本数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t tree_count() const noexcept;

    // {
    //   責務: [node_count: 連結配列の節点数を返す],
    //   戻り値: [count: 全木の節点数の合計],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t node_count() const noexcept;

    // {
    //   責務: [fingerprint: 森の構造と値から FNV-1a の指紋を作る（学習結果の再現確認に使う）],
    //   処理: [1: 各節点の特徴・しきい値・子・値をビット列として順に混ぜる 2: 64 bit の値を返す],
    //   戻り値: [hash: 指紋],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::uint64_t fingerprint() const noexcept;

  private:
    std::vector<ForestNode> nodes_;
    std::vector<std::size_t> roots_;
};

// {
//   責務: [extract_features: 局面を手番側視点の固定長の特徴ベクトルにする],
//   処理: [
//     1: 盤上の駒を数え、手番側の駒種1..14を添字 0..13、相手側を添字 14..27 に入れる
//     2: 持ち駒を数え、手番側の種1..7を添字 28..34、相手側を添字 35..41 に入れる
//   ],
//   引数: [position: 特徴を作る局面（変更しない）],
//   戻り値: [features: 特徴ベクトル],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] FeatureVector extract_features(const Position& position);

// {
//   責務: [train_random_forest: 対局単位の bootstrap と特徴の部分抽出で回帰木を作り、連結配列の森にする],
//   処理: [
//     1: 木ごとに seed から乱数を作り、対局の識別子を重複を許して抽出する（対局単位の bootstrap）
//     2: 各分岐で √d 個の特徴を無作為に選び、分散減少が最大の分割を取る
//     3: 葉の値は教師値の平均。深さ上限・葉の最小件数・同一教師値で止める
//     4: 全木の節点を1つの配列に連結して森を作る
//   ],
//   引数: [samples: 学習データ（空でないこと）] [options: 学習設定],
//   戻り値: [forest: 学習した森],
//   副作用: [なし],
//   エラー: [samples が空、trees が 0、min_leaf が 0 なら std::invalid_argument]
// }
[[nodiscard]] RandomForest train_random_forest(const std::vector<TrainingSample>& samples,
                                               const ForestTrainOptions& options);

// {
//   責務: [SelfPlayOptions: 自己対局による学習データの生成条件を保持する],
//   フィールド: [
//     seed: 一様ランダム着手の乱数の種,
//     games: 生成する対局数,
//     max_plies: 1対局の手数上限（上限に達したら引き分け扱い）
//   ],
//   補足: [既定値は暫定の preset（Issue #477）。外部棋譜は使わない]
// }
struct SelfPlayOptions {
    std::uint64_t seed{1};
    std::size_t games{32};
    std::uint32_t max_plies{120};
};

// {
//   責務: [generate_self_play_samples: 一様ランダム着手の自己対局から、勝敗で付けた教師値つきの学習データを作る],
//   処理: [
//     1: 対局ごとに Core の終端判定と手の列挙で局面を進める
//     2: 決着した対局は勝者・敗者から、各局面の手番側視点の教師値を付ける
//     3: 上限手数まで決着しなければ、最終局面の駒得（手番側視点）を換算して代用する
//   ],
//   引数: [options: 自己対局の条件],
//   戻り値: [samples: 学習データ。game_id は対局の順番],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::vector<TrainingSample> generate_self_play_samples(const SelfPlayOptions& options);

} // namespace kadoka::shogi::random_forest
