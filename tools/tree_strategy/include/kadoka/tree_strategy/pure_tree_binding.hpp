#pragma once

// {
//   責務: [Pure Tree の辺の統計を、探索戦略（TreeSearchStrategy）が使う子統計へ写す接続点を提供する],
//   依存: [kadoka_shogi_tree_strategy] [kadoka_shogi_pure_tree]
// }

#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <span>

namespace kadoka::tree_strategy {

// {
//   責務: [EdgePriorFunction: 辺から事前確率を得る関数（PUCTの prior hook）],
//   処理: [1: 辺を受け取り事前確率を返す],
//   引数: [edge: 事前確率を求める辺],
//   戻り値: [prior: 事前確率（0以上の有限値）],
//   副作用: [呼び出し側の関数に依存する],
//   エラー: [返した値が負または非有限なら、利用側で invalid_argument になる]
// }
using EdgePriorFunction = std::function<double(const kadoka::shogi::tree::PureTreeEdge& edge)>;

// {
//   責務: [edge_to_child_stats: Pure Tree の辺の統計を探索戦略の子統計（ChildStats）へ写す],
//   処理: [1: 訪問回数が uint32 に収まるか確かめる] [2: 平均価値が有限か確かめる] [3: 価値の合計を平均価値と訪問回数の積で作る] [4: 事前確率を検証して設定する],
//   引数: [edge: 写す辺（平均価値は価値の合計を訪問回数で割った値）] [prior: 事前確率（0以上の有限値）],
//   戻り値: [child: 探索戦略に渡す子統計],
//   副作用: [なし],
//   エラー: [訪問回数が uint32 を超える、平均価値が非有限、事前確率が負または非有限なら invalid_argument]
// }
[[nodiscard]] ChildStats edge_to_child_stats(const kadoka::shogi::tree::PureTreeEdge& edge, double prior);

// {
//   責務: [select_edge_index: Pure Tree の候補辺から、探索戦略で次に訪問する辺の添字を選ぶ],
//   処理: [1: 各辺を子統計へ写す（事前確率は prior_of で得る。prior_of が空なら 0）] [2: 戦略の select_child に渡す] [3: 選ばれた添字を返す],
//   引数: [strategy: 使う探索戦略] [edges: 候補辺（同じ親に属する。空でもよい）] [prior_of: 辺の事前確率を返す関数（空なら全辺 0）],
//   戻り値: [index: 選んだ辺の添字（edges 上の位置）。候補が無ければ nullopt],
//   副作用: [なし],
//   エラー: [edge_to_child_stats と select_child の検査に従い invalid_argument]
// }
[[nodiscard]] std::optional<std::size_t> select_edge_index(const TreeSearchStrategy& strategy,
                                                           std::span<const kadoka::shogi::tree::PureTreeEdge> edges,
                                                           const EdgePriorFunction& prior_of);

} // namespace kadoka::tree_strategy
