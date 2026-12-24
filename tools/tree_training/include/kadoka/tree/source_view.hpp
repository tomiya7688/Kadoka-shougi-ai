#pragma once
#include "kadoka/tree/pure_tree.hpp"

#include <array>
#include <string>
#include <vector>

namespace kadoka::shogi::tree {

/*
{
  "責務": {
    "SourceWeights": "出所ごとの重みを TreeSource の値を添字として並べた表を表す"
  },
  "処理": [
    "各出所の重みを保持する。重みは有限かつ0以上で、全体の合計は正でなければならない"
  ],
  "補足": [
    "添字は static_cast<std::size_t>(TreeSource) で得る。重みの正本は呼び出し側（Recipe 等）が決める"
  ]
}
*/
using SourceWeights = std::array<double, kTreeSourceCount>;

/*
{
  "責務": {
    "WeightedEdgeStats": "出所の重みを掛けて合算した、辺1本分の統計を保持する"
  },
  "フィールド": {
    "edge_id": "辺識別子",
    "weighted_visits": "出所ごとの訪問回数に重みを掛けて合計した値",
    "weighted_wins": "出所ごとの勝数に重みを掛けて合計した値",
    "weighted_losses": "出所ごとの敗数に重みを掛けて合計した値",
    "weighted_value_sum": "出所ごとの評価値の合計に重みを掛けて合計した値",
    "weighted_mean_value": "weighted_value_sum を weighted_visits で割った値。訪問が0なら0"
  },
  "処理": [
    "元の木の統計を変えずに、重み付きの見え方を保持する"
  ],
  "補足": [
    "木そのものは変更しない。同じ木に対して重みの表を変えれば、別の見え方を得られる"
  ]
}
*/
struct WeightedEdgeStats {
    std::string edge_id{};
    double weighted_visits{0.0};
    double weighted_wins{0.0};
    double weighted_losses{0.0};
    double weighted_value_sum{0.0};
    double weighted_mean_value{0.0};
};

/*
{
  "責務": {
    "build_weighted_edge_view": "木の辺ごとの出所別統計を、出所の重みで合算した見え方を作る"
  },
  "処理": [
    "重みの表が有限かつ0以上で、合計が正であることを確かめる",
    "木を検証し、辺ごとに各出所の統計へ重みを掛けて合計する",
    "合計した訪問回数が0の辺の平均評価値は0とする"
  ],
  "引数": {
    "tree": "統計を読む木。変更しない",
    "weights": "出所ごとの重み"
  },
  "戻り値": [
    "辺の並びと同じ順序の、重み付き統計の一覧"
  ],
  "エラー": [
    "重みが負・非有限・全て0の場合、または木が不正な場合は std::invalid_argument を送出する"
  ],
  "補足": [
    "空木では空の一覧を返す。木の全体統計は使わず、出所別統計だけを合算する"
  ]
}
*/
[[nodiscard]] std::vector<WeightedEdgeStats> build_weighted_edge_view(const PureTree& tree,
                                                                      const SourceWeights& weights);

} /* namespace kadoka::shogi::tree */
