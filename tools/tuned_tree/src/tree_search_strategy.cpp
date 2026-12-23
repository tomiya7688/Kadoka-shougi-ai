#include "kadoka/tree/tree_search_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace kadoka::shogi::tree {
namespace {

/* {
  "責務": {"validate_context": "親ノードと候補辺の値・整合性を検証する"},
  "処理": [
    "親の識別子と統計（勝敗引分の合計が訪問数以内、平均価値が[-1,1]）を検証する",
    "候補辺が親に属し、IDが空でなく一意で、統計が整合していることを検証する"
  ],
  "引数": {
    "parent": "候補辺の親となるノード",
    "candidates": "検証する候補辺"
  },
  "戻り値": {},
  "エラー": {"std::invalid_argument": "いずれかの検証に失敗した"}
} */
void validate_context(
    const PureTreeNode& parent,
    std::span<const PureTreeEdge> candidates) {
    if (parent.id.empty()) {
        throw std::invalid_argument("parent node id must not be empty");
    }
    if (!std::isfinite(parent.mean_value)
        || parent.mean_value < -1.0 || parent.mean_value > 1.0) {
        throw std::invalid_argument("parent mean_value must be finite and in [-1, 1]");
    }
    if (parent.wins > parent.visits
        || parent.losses > parent.visits - parent.wins
        || parent.draws > parent.visits - parent.wins - parent.losses) {
        throw std::invalid_argument("parent outcome counts exceed visits");
    }
    std::unordered_set<std::string_view> ids;
    ids.reserve(candidates.size());
    for (const PureTreeEdge& edge : candidates) {
        if (edge.id.empty() || edge.parent_node_id != parent.id
            || edge.child_node_id.empty() || edge.move_usi.empty()) {
            throw std::invalid_argument("candidate edge is incomplete or has another parent");
        }
        if (!ids.insert(edge.id).second) {
            throw std::invalid_argument("candidate edge ids must be unique");
        }
        if (!std::isfinite(edge.mean_value)
            || edge.mean_value < -1.0 || edge.mean_value > 1.0) {
            throw std::invalid_argument("edge mean_value must be finite and in [-1, 1]");
        }
        if (edge.wins > edge.visits
            || edge.losses > edge.visits - edge.wins
            || edge.draws > edge.visits - edge.wins - edge.losses) {
            throw std::invalid_argument("edge outcome counts exceed visits");
        }
    }
}

/* {
  "責務": {"validate_exploration": "探索係数が有限かつ0以上であることを検証する"},
  "処理": ["係数が有限かつ0以上か確認する"],
  "引数": {"exploration": "検証する探索係数"},
  "戻り値": {},
  "エラー": {"std::invalid_argument": "係数が負または有限でない"}
} */
void validate_exploration(double exploration) {
    if (!std::isfinite(exploration) || exploration < 0.0) {
        throw std::invalid_argument("exploration must be finite and non-negative");
    }
}

} // namespace

/* {
  "責務": {"choose_edge": "score_edgesの結果から最大スコアの辺IDを選ぶ"},
  "処理": [
    "score_edgesでスコアを計算する",
    "候補が空ならnulloptを返す",
    "スコアが大きい方を優先し、同点なら辺IDが小さい方を選ぶ"
  ],
  "引数": {
    "parent": "候補辺の親となるノード",
    "candidates": "選択の対象となる候補辺"
  },
  "戻り値": {"edge_id": "選んだ辺のID。候補が空ならnullopt"},
  "エラー": {"std::invalid_argument": "score_edgesと同じ条件"}
} */
std::optional<std::string> TreeSearchStrategy::choose_edge(
    const PureTreeNode& parent,
    std::span<const PureTreeEdge> candidates) const {
    std::vector<TreeSearchScore> scores = score_edges(parent, candidates);
    if (scores.empty()) return std::nullopt;
    const auto best = std::max_element(
        scores.begin(),
        scores.end(),
        [](const TreeSearchScore& lhs, const TreeSearchScore& rhs) {
            if (lhs.score != rhs.score) return lhs.score < rhs.score;
            return lhs.edge_id > rhs.edge_id;
        }
    );
    return best->edge_id;
}

/* {
  "責務": {"UctStrategy": "探索係数を保持してUCT戦略を作る"},
  "処理": ["探索係数を検証して保持する"],
  "引数": {"exploration": "探索係数C（0以上の有限値）"},
  "フィールド": {"exploration_": "探索係数C"},
  "エラー": {"std::invalid_argument": "探索係数が負または有限でない"}
} */
UctStrategy::UctStrategy(double exploration)
    : exploration_(exploration) {
    validate_exploration(exploration_);
}

/* {
  "責務": {"id": "UCT戦略の識別子を返す"},
  "戻り値": {"id": "kadoka.tree_search.uct.v1"}
} */
std::string_view UctStrategy::id() const noexcept {
    return "kadoka.tree_search.uct.v1";
}

/* {
  "責務": {"score_edges": "UCTのスコアを候補辺ごとに計算する"},
  "処理": [
    "親と候補辺を検証する",
    "親の訪問数からlog(N + 1)を求める",
    "未訪問の辺には正の無限大を付ける",
    "訪問済みの辺にはQ + C * sqrt(log(N + 1) / n) を付ける"
  ],
  "引数": {
    "parent": "候補辺の親となるノード",
    "candidates": "スコアを付ける候補辺"
  },
  "戻り値": {"scores": "候補と同じ順序のUCTスコア一覧"},
  "エラー": {
    "std::invalid_argument": "親または候補の値が不正",
    "std::overflow_error": "訪問済みの辺のスコアが有限値にならない"
  }
} */
std::vector<TreeSearchScore> UctStrategy::score_edges(
    const PureTreeNode& parent,
    std::span<const PureTreeEdge> candidates) const {
    validate_context(parent, candidates);
    std::vector<TreeSearchScore> result;
    result.reserve(candidates.size());
    const double parent_term = std::log(
        static_cast<double>(parent.visits) + 1.0
    );
    for (const PureTreeEdge& edge : candidates) {
        // 未訪問の辺は探索を優先させるため正の無限大にする
        const double score = edge.visits == 0
            ? std::numeric_limits<double>::infinity()
            : edge.mean_value + exploration_
                * std::sqrt(parent_term / static_cast<double>(edge.visits));
        if (edge.visits != 0 && !std::isfinite(score)) {
            throw std::overflow_error("UCT score overflow");
        }
        result.push_back(TreeSearchScore{edge.id, score});
    }
    return result;
}

/* {
  "責務": {"PuctStrategy": "探索係数とprior関数を保持してPUCT戦略を作る"},
  "処理": [
    "探索係数を検証する",
    "prior関数が空でないことを確認する",
    "探索係数とprior関数を保持する"
  ],
  "引数": {
    "exploration": "探索係数C（0以上の有限値）",
    "prior_function": "候補辺の事前確率を返す関数"
  },
  "フィールド": {
    "exploration_": "探索係数C",
    "prior_function_": "候補辺の事前確率を返す関数"
  },
  "エラー": {
    "std::invalid_argument": "探索係数が不正、またはprior関数が空"
  }
} */
PuctStrategy::PuctStrategy(
    double exploration,
    TreePriorFunction prior_function)
    : exploration_(exploration), prior_function_(std::move(prior_function)) {
    validate_exploration(exploration_);
    if (!prior_function_) {
        throw std::invalid_argument("PUCT requires a prior function");
    }
}

/* {
  "責務": {"id": "PUCT戦略の識別子を返す"},
  "戻り値": {"id": "kadoka.tree_search.puct.v1"}
} */
std::string_view PuctStrategy::id() const noexcept {
    return "kadoka.tree_search.puct.v1";
}

/* {
  "責務": {"score_edges": "PUCTのスコアを候補辺ごとに計算する"},
  "処理": [
    "親と候補辺を検証する",
    "候補ごとにpriorを取得し、負や非有限の値を拒否して合計する",
    "合計が正の有限値であることを確認する",
    "priorを合計で正規化し、Q + C * P * sqrt(N) / (1 + n) を付ける"
  ],
  "引数": {
    "parent": "候補辺の親となるノード",
    "candidates": "スコアを付ける候補辺"
  },
  "戻り値": {"scores": "候補と同じ順序のPUCTスコア一覧"},
  "エラー": {
    "std::invalid_argument": "親・候補の値が不正、priorが負・非有限、またはprior合計が正の有限値でない",
    "std::overflow_error": "スコアが有限値にならない"
  }
} */
std::vector<TreeSearchScore> PuctStrategy::score_edges(
    const PureTreeNode& parent,
    std::span<const PureTreeEdge> candidates) const {
    validate_context(parent, candidates);
    std::vector<TreeSearchScore> result;
    result.reserve(candidates.size());
    if (candidates.empty()) return result;

    std::vector<double> priors;
    priors.reserve(candidates.size());
    long double total_prior = 0.0L;
    for (const PureTreeEdge& edge : candidates) {
        const double prior = prior_function_(parent, edge);
        if (!std::isfinite(prior) || prior < 0.0) {
            throw std::invalid_argument("PUCT prior must be finite and non-negative");
        }
        priors.push_back(prior);
        total_prior += static_cast<long double>(prior);
    }
    if (!(total_prior > 0.0L) || !std::isfinite(total_prior)) {
        throw std::invalid_argument("PUCT priors must have a finite positive sum");
    }

    const double parent_scale = std::sqrt(static_cast<double>(parent.visits));
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const PureTreeEdge& edge = candidates[index];
        const double normalized_prior = static_cast<double>(
            static_cast<long double>(priors[index]) / total_prior
        );
        const double exploration = exploration_ * normalized_prior * parent_scale
            / (1.0 + static_cast<double>(edge.visits));
        const double score = edge.mean_value + exploration;
        if (!std::isfinite(score)) {
            throw std::overflow_error("PUCT score overflow");
        }
        result.push_back(TreeSearchScore{edge.id, score});
    }
    return result;
}

} // namespace kadoka::shogi::tree
