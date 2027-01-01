#include "kadoka/tree/source_view.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::tree {
namespace {

/*
{
  "責務": {
    "require_valid_weights": "出所の重みの表が使えることを確認する"
  },
  "処理": [
    "各重みが有限かつ0以上であることを確かめる",
    "全出所の合計が正であることを確かめる"
  ],
  "引数": {
    "weights": "検査する重みの表"
  },
  "戻り値": [],
  "エラー": [
    "負・非有限の重み、または合計が0以下の場合は std::invalid_argument を送出する"
  ]
}
*/
void require_valid_weights(const SourceWeights& weights) {
    double total = 0.0;
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0) {
            throw std::invalid_argument("source weight must be finite and non-negative");
        }
        total += weight;
    }
    if (!(total > 0.0)) {
        throw std::invalid_argument("source weights must have a positive total");
    }
}

} /* namespace */

/*
{
  "責務": {
    "build_weighted_edge_view": "木の辺ごとの出所別統計を、出所の重みで合算した見え方を作る"
  },
  "処理": [
    "重みの表を検査する",
    "木を検証する",
    "辺ごとに、出所の添字の順に訪問・勝敗・評価値の合計へ重みを掛けて足し合わせる",
    "重み付き訪問回数が0の辺の平均評価値は0とする"
  ],
  "引数": {
    "tree": "統計を読む木。変更しない",
    "weights": "出所ごとの重み"
  },
  "戻り値": [
    "辺の並びと同じ順序の、重み付き統計の一覧"
  ],
  "エラー": [
    "重みが不正な場合、または木が不正な場合は std::invalid_argument を送出する"
  ]
}
*/
std::vector<WeightedEdgeStats> build_weighted_edge_view(const PureTree& tree, const SourceWeights& weights) {
    require_valid_weights(weights);
    validate_pure_tree(tree);

    std::vector<WeightedEdgeStats> view;
    view.reserve(tree.edges().size());
    for (const PureTreeEdge& edge : tree.edges()) {
        WeightedEdgeStats stats{};
        stats.edge_id = edge.id;
        for (std::size_t index = 0; index < kTreeSourceCount; ++index) {
            const SourceStats& source = edge.source_stats[index];
            const double weight = weights[index];
            stats.weighted_visits += weight * static_cast<double>(source.visits);
            stats.weighted_wins += weight * static_cast<double>(source.wins);
            stats.weighted_losses += weight * static_cast<double>(source.losses);
            stats.weighted_value_sum += weight * source.value_sum;
        }
        // 重み付き訪問が0の辺は、評価値の合計も0になるため平均を0とする。
        stats.weighted_mean_value =
            stats.weighted_visits > 0.0 ? stats.weighted_value_sum / stats.weighted_visits : 0.0;
        view.push_back(std::move(stats));
    }
    return view;
}

} /* namespace kadoka::shogi::tree */
