#include "kadoka/tree/tree_training.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace kadoka::shogi::tree {
namespace {

/*
{
  "責務": {
    "require_identity": "識別子が空でないことを確認する"
  },
  "処理": [
    "空文字列なら std::invalid_argument を送出する"
  ],
  "引数": {
    "value": "検査する識別子",
    "field": "エラーメッセージに出す項目名"
  },
  "戻り値": []
}
*/
void require_identity(const std::string& value, const char* field) {
    if (value.empty()) {
        throw std::invalid_argument(std::string(field) + " must not be empty");
    }
}

/*
{
  "責務": {
    "require_value": "評価値が有限かつ -1 以上 1 以下であることを確認する"
  },
  "処理": [
    "範囲外または非有限なら std::invalid_argument を送出する"
  ],
  "引数": {
    "value": "検査する評価値"
  },
  "戻り値": []
}
*/
void require_value(double value) {
    if (!std::isfinite(value) || value < -1.0 || value > 1.0) {
        throw std::invalid_argument("step value must be finite and in [-1, 1]");
    }
}

/*
{
  "責務": {
    "accumulate": "ノードまたは辺の全体統計と出所別統計へ1回分の結果を加算する"
  },
  "処理": [
    "全体の平均評価値を加算前の訪問回数で重み付けして更新する",
    "全体と出所別の訪問回数を1増やす",
    "結果に応じて勝数・敗数・引分数を増やす。引分けは出所別統計に持たない",
    "出所別の評価値の合計へ評価値を加える"
  ],
  "引数": {
    "stats": "加算対象（PureTreeNode または PureTreeEdge）",
    "source": "出所",
    "outcome": "その手を選んだ側の結果",
    "value": "その手を選んだ側の視点の評価値（検証済み）"
  },
  "戻り値": [],
  "補足": [
    "出所の添字は TreeSource の値で求める。範囲は呼び出し側で検証済みとする"
  ]
}
*/
template <typename Stats> void accumulate(Stats& stats, TreeSource source, TreeOutcome outcome, double value) {
    const auto previous_visits = static_cast<double>(stats.visits);
    const double mean = (stats.mean_value * previous_visits + value) / (previous_visits + 1.0);
    stats.mean_value = std::clamp(mean, -1.0, 1.0);
    stats.visits += 1;

    auto& source_stats = stats.source_stats[static_cast<std::size_t>(source)];
    source_stats.visits += 1;
    source_stats.value_sum += value;
    switch (outcome) {
    case TreeOutcome::win:
        stats.wins += 1;
        source_stats.wins += 1;
        break;
    case TreeOutcome::loss:
        stats.losses += 1;
        source_stats.losses += 1;
        break;
    case TreeOutcome::draw:
        stats.draws += 1;
        break;
    }
}

} /* namespace */

/*
{
  "責務": {
    "apply_training_games": "対局の手順を木へ出所別に加算し、加算後の木を返す"
  },
  "処理": [
    "木の節と辺を作業用に複製し、対局を順に検証する",
    "加算済みの (game_id, dataset_id) の組は飛ばす",
    "手順ごとに、根からの連続性を確認して辺と子ノードへ加算する",
    "加算後の木を作り直して検証し、結果を返す。途中で失敗した場合は入力を変更しない"
  ],
  "引数": {
    "tree": "加算前の木",
    "ledger": "加算前の加算履歴",
    "games": "加算する対局の一覧（順序どおりに加算する）"
  },
  "戻り値": [
    "加算後の木・履歴・件数"
  ],
  "エラー": [
    "根のない木への加算、空の識別子、空の手順、範囲外の出所、未知の辺、親子関係の不整合、範囲外の評価値は std::invalid_argument を送出する"
  ]
}
*/
TrainingApplyResult apply_training_games(const PureTree& tree, const TrainingLedger& ledger,
                                         const std::vector<TrainingGame>& games) {
    std::vector<PureTreeNode> nodes = tree.nodes();
    std::vector<PureTreeEdge> edges = tree.edges();

    std::unordered_map<std::string, std::size_t> node_index;
    node_index.reserve(nodes.size());
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        node_index.emplace(nodes[index].id, index);
    }
    std::unordered_map<std::string, std::size_t> edge_index;
    edge_index.reserve(edges.size());
    for (std::size_t index = 0; index < edges.size(); ++index) {
        edge_index.emplace(edges[index].id, index);
    }

    const std::optional<std::string> root = tree.root_node_id();
    TrainingApplyResult result{};
    result.ledger = ledger;

    for (const auto& game : games) {
        require_identity(game.game_id, "game id");
        require_identity(game.dataset_id, "dataset id");
        if (game.steps.empty()) {
            throw std::invalid_argument("game steps must not be empty");
        }
        if (static_cast<std::size_t>(game.source) >= kTreeSourceCount) {
            throw std::invalid_argument("unknown tree source");
        }

        const auto key = std::make_pair(game.game_id, game.dataset_id);
        if (result.ledger.applied_keys.count(key) != 0) {
            ++result.skipped_duplicates;
            continue;
        }
        if (!root.has_value()) {
            throw std::invalid_argument("training requires a tree with a root");
        }

        std::string parent = *root;
        for (const auto& step : game.steps) {
            require_value(step.value);
            const auto edge_found = edge_index.find(step.edge_id);
            if (edge_found == edge_index.end()) {
                throw std::invalid_argument("game step references an unknown edge");
            }
            PureTreeEdge& edge = edges[edge_found->second];
            if (edge.parent_node_id != parent) {
                throw std::invalid_argument("game step does not continue from the previous node");
            }
            const auto child_found = node_index.find(edge.child_node_id);
            if (child_found == node_index.end()) {
                throw std::invalid_argument("edge references an unknown child node");
            }
            PureTreeNode& child = nodes[child_found->second];

            accumulate(edge, game.source, step.outcome, step.value);
            accumulate(child, game.source, step.outcome, step.value);
            const auto source_index = static_cast<std::size_t>(game.source);
            result.ledger.value_square_sums["edge:" + edge.id][source_index] += step.value * step.value;
            result.ledger.value_square_sums["node:" + child.id][source_index] += step.value * step.value;
            parent = edge.child_node_id;
        }

        result.ledger.applied_keys.insert(key);
        ++result.applied_games;
    }

    PureTree rebuilt = PureTree::empty();
    for (const auto& node : nodes) {
        rebuilt.add_node(node);
    }
    if (root.has_value()) {
        rebuilt.set_root(*root);
    }
    for (const auto& edge : edges) {
        rebuilt.add_edge(edge);
    }
    validate_pure_tree(rebuilt);
    result.tree = std::move(rebuilt);
    return result;
}

} /* namespace kadoka::shogi::tree */
