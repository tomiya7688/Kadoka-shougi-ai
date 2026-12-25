#include "kadoka/tree_strategy/pure_tree_binding.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace kadoka::tree_strategy {

ChildStats edge_to_child_stats(const kadoka::shogi::tree::PureTreeEdge& edge, const double prior) {
    // 訪問回数は ChildStats の uint32 に収まる必要がある。黙って切り捨てない。
    if (edge.visits > std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("edge visits exceed the uint32 range of ChildStats");
    if (!std::isfinite(edge.mean_value))
        throw std::invalid_argument("edge mean_value must be finite");
    if (!std::isfinite(prior) || prior < 0.0)
        throw std::invalid_argument("prior must be finite and non-negative");

    ChildStats child;
    child.visits = static_cast<std::uint32_t>(edge.visits);
    // 平均価値 = 価値の合計 / 訪問回数 なので、合計は平均と訪問回数の積で戻せる。
    child.value_sum = edge.mean_value * static_cast<double>(edge.visits);
    child.prior = prior;
    return child;
}

std::optional<std::size_t> select_edge_index(const TreeSearchStrategy& strategy,
                                             std::span<const kadoka::shogi::tree::PureTreeEdge> edges,
                                             const EdgePriorFunction& prior_of) {
    std::vector<ChildStats> children;
    children.reserve(edges.size());
    for (const auto& edge : edges) {
        // prior_of が空の時は全辺の事前確率を 0 とする（UCT は事前確率を使わない）。
        const double prior = prior_of ? prior_of(edge) : 0.0;
        children.push_back(edge_to_child_stats(edge, prior));
    }
    return strategy.select_child(children);
}

} // namespace kadoka::tree_strategy
