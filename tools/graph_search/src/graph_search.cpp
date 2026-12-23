#include "kadoka/graph_search/graph_search.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kadoka::shogi::graph_search {
namespace {

/*
{
  "責務": { "kNoChild": "子が未作成の辺を表す番号" },
  "戻り値": { "value": "辺の子ノード番号に入れる無効値" }
}
*/
constexpr std::size_t kNoChild = std::numeric_limits<std::size_t>::max();

/*
{
  "責務": { "Edge": "親ノードの 1 手について、事前確率・訪問回数・価値の合計・子ノード番号を保持する" },
  "フィールド": {
    "move": "親局面の合法手",
    "prior": "正規化済みの事前確率",
    "visits": "この辺を通った回数",
    "value_sum": "親の手番側の視点での価値の合計",
    "child": "子ノードの番号。未作成なら kNoChild"
  }
}
*/
struct Edge {
    Move move{};
    double prior{0.0};
    std::uint64_t visits{0};
    double value_sum{0.0};
    std::size_t child{kNoChild};
};

/*
{
  "責務": { "Node": "1 局面に対応するノードの局面・辺・訪問回数・終端情報を保持する" },
  "フィールド": {
    "position": "ノードの局面",
    "edges": "合法手ごとの辺。終端ノードでは空",
    "visits": "このノードを経由して選択された回数",
    "terminal": "終端なら true",
    "terminal_value": "終端のときの手番側の視点の価値 [-1,1]"
  }
}
*/
struct Node {
    Position position{};
    std::vector<Edge> edges{};
    std::uint64_t visits{0};
    bool terminal{false};
    double terminal_value{0.0};
};

/*
{
  "責務": { "PathStep": "1 回の選択で通ったノードと辺の組を保持する" },
  "フィールド": { "node": "親ノードの番号", "edge": "選んだ辺の番号" }
}
*/
struct PathStep {
    std::size_t node;
    std::size_t edge;
};

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": { "same": "同じ手なら true" },
  "副作用": { "なし": "" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "terminal_value_for": "終端判定を、手番側の視点の価値 [-1,1] に変換する" },
  "処理": [
    "勝者が手番側なら +1、勝者が相手なら -1",
    "敗者が手番側なら -1、敗者が相手なら +1",
    "勝敗が無ければ 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "side": "判定対象の局面の手番"
  },
  "戻り値": { "value": "手番側の視点の価値" },
  "副作用": { "なし": "" }
}
*/
double terminal_value_for(const TerminalPositionResult& terminal, Color side) {
    if (terminal.winner) {
        return *terminal.winner == side ? 1.0 : -1.0;
    }
    if (terminal.loser) {
        return *terminal.loser == side ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "Searcher": "1 回の探索の作業状態（ノード表・辺・統計・停止理由）を持ち、選択・展開・逆伝播を行う" },
  "フィールド": {
    "budget_": "予算",
    "config_": "共有方式と探索定数",
    "evaluator_": "NN の口",
    "nodes_": "ノードの表。番号は添字",
    "index_": "局面識別子から既存ノードの番号への対応（Graph のときだけ使う）",
    "stats_": "使用量",
    "stop_": "予算に達したときの停止理由"
  },
  "補足": ["ノードの参照は vector の再確保で無効になるため、番号で扱う"]
}
*/
class Searcher {
  public:
    /*
    {
      "責務": { "Searcher": "予算・設定・評価器を受けて探索の作業状態を作る" },
      "引数": {
        "budget": "予算",
        "config": "共有方式と探索定数",
        "evaluator": "NN の口"
      }
    }
    */
    Searcher(const GraphSearchBudget& budget, const GraphSearchConfig& config, PolicyValueEvaluator& evaluator)
        : budget_(budget), config_(config), evaluator_(evaluator) {}

    /*
    {
      "責務": { "create_node": "局面からノードを作る。Graph では同一局面の既存ノードを返し、評価を省く" },
      "処理": [
        "ノード数の上限に達していれば stop_ を node_limit にして空を返す",
        "終端なら評価せずに終端価値を持つノードを作る",
        "評価回数の上限に達していれば stop_ を eval_limit にして空を返す",
        "合法手ごとに NN の事前確率を正規化して辺を作り、価値を [-1,1] に丸める"
      ],
      "引数": {
        "position": "ノードにする局面",
        "value": "新しく評価したときの手番側の視点の価値（出力）"
      },
      "戻り値": { "index": "ノード番号。予算に達したときは空" },
      "副作用": { "状態": "nodes_・index_・stats_ を更新する。予算に達したときは何も変えない" },
      "エラー": { "std::invalid_argument": "priors の長さが合法手数と違う、または有限でない・負の値を含む場合" }
    }
    */
    std::optional<std::size_t> create_node(const Position& position, double& value);

    /*
    {
      "責務": { "simulate": "根から 1 回の選択と逆伝播を行う" },
      "処理": [
        "終端に達したら終端価値、経路上の既存ノードへ戻ったら引分 0 を価値にする",
        "未作成の辺に当たったら子を作り（または共有先を再利用し）、その評価を価値にする",
        "価値を経路の辺と親ノードへ、手番ごとに符号を反転して加える"
      ],
      "戻り値": { "done": "完了したら true。予算に達して途中で止めたら false（何も更新しない）" },
      "副作用": { "状態": "nodes_・stats_ を更新する" }
    }
    */
    bool simulate();

    /*
    {
      "責務": { "select_edge": "PUCT の式で、ノードの中から次に辿る辺の番号を選ぶ" },
      "処理": [
        "各辺の Q（平均価値）と U = c_puct * P * sqrt(N+1) / (1+n) の和を求める",
        "最大の辺を選ぶ。同点は先頭の辺"
      ],
      "引数": { "node": "選択元のノード" },
      "戻り値": { "index": "選んだ辺の番号。辺が空なら 0 を返す（呼び出し側で避ける）" },
      "副作用": { "なし": "" }
    }
    */
    [[nodiscard]] std::size_t select_edge(const Node& node) const;

    std::vector<Node> nodes_{};
    std::unordered_map<std::string, std::size_t> index_{};
    GraphSearchStats stats_{};
    std::string stop_{};

  private:
    GraphSearchBudget budget_;
    GraphSearchConfig config_;
    PolicyValueEvaluator& evaluator_;
};

std::optional<std::size_t> Searcher::create_node(const Position& position, double& value) {
    if (budget_.max_nodes > 0 && nodes_.size() >= budget_.max_nodes) {
        stop_ = "node_limit";
        return std::nullopt;
    }
    Node node;
    node.position = position;
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    const std::vector<Move> moves = generate_legal_moves(position);
    if (terminal.status != TerminalPositionStatus::Ongoing || moves.empty()) {
        // 手番側に指す手が無い場合は負けとして扱う
        node.terminal = true;
        node.terminal_value = terminal.status != TerminalPositionStatus::Ongoing
                                  ? terminal_value_for(terminal, position.side_to_move())
                                  : -1.0;
        value = node.terminal_value;
    } else {
        if (stats_.evals >= budget_.max_evals) {
            stop_ = "eval_limit";
            return std::nullopt;
        }
        ++stats_.evals;
        const PolicyValueOutput output = evaluator_.evaluate(position, moves);
        if (output.priors.size() != moves.size()) {
            throw std::invalid_argument("graph search priors must match the number of legal moves");
        }
        double total = 0.0;
        for (const double prior : output.priors) {
            if (!std::isfinite(prior) || prior < 0.0) {
                throw std::invalid_argument("graph search priors must be finite and non-negative");
            }
            total += prior;
        }
        if (!std::isfinite(output.value)) {
            throw std::invalid_argument("graph search value must be finite");
        }
        node.edges.reserve(moves.size());
        for (std::size_t i = 0; i < moves.size(); ++i) {
            Edge edge;
            edge.move = moves[i];
            // 合計が 0 のときは一様にする（仮の扱い。#223）
            edge.prior = total > 0.0 ? output.priors[i] / total : 1.0 / static_cast<double>(moves.size());
            node.edges.push_back(edge);
        }
        value = std::clamp(output.value, -1.0, 1.0);
    }
    nodes_.push_back(std::move(node));
    ++stats_.nodes;
    return nodes_.size() - 1;
}

std::size_t Searcher::select_edge(const Node& node) const {
    const double sqrt_visits = std::sqrt(static_cast<double>(node.visits) + 1.0);
    std::size_t best = 0;
    double best_score = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < node.edges.size(); ++i) {
        const Edge& edge = node.edges[i];
        const double q = edge.visits > 0 ? edge.value_sum / static_cast<double>(edge.visits) : 0.0;
        const double u = config_.c_puct * edge.prior * sqrt_visits / (1.0 + static_cast<double>(edge.visits));
        if (q + u > best_score) {
            best_score = q + u;
            best = i;
        }
    }
    return best;
}

bool Searcher::simulate() {
    std::vector<PathStep> path;
    std::vector<std::size_t> on_path{0};
    std::size_t current = 0;
    double value = 0.0; // 最後に到達したノードの手番側の視点

    while (true) {
        if (nodes_[current].terminal) {
            value = nodes_[current].terminal_value;
            break;
        }
        const std::size_t edge_index = select_edge(nodes_[current]);
        path.push_back({current, edge_index});
        std::size_t child = nodes_[current].edges[edge_index].child;
        bool fresh = false;
        if (child == kNoChild) {
            const Position next = nodes_[current].position.after_move(nodes_[current].edges[edge_index].move);
            if (config_.sharing == SharingMode::Graph) {
                const auto found = index_.find(position_key(next));
                if (found != index_.end()) {
                    child = found->second;
                    ++stats_.transposition_hits;
                }
            }
            if (child == kNoChild) {
                double leaf_value = 0.0;
                const std::optional<std::size_t> made = create_node(next, leaf_value);
                if (!made) {
                    return false;
                }
                child = *made;
                fresh = true;
                value = leaf_value;
                if (config_.sharing == SharingMode::Graph) {
                    index_.emplace(position_key(next), child);
                }
            }
            nodes_[current].edges[edge_index].child = child;
        }
        if (std::find(on_path.begin(), on_path.end(), child) != on_path.end()) {
            ++stats_.cycle_draws;
            value = 0.0;
            break;
        }
        if (fresh) {
            break;
        }
        on_path.push_back(child);
        current = child;
    }

    // 逆伝播。最後の辺の親は相手の視点になるため、手ごとに符号を反転する
    double perspective = value;
    for (auto step = path.rbegin(); step != path.rend(); ++step) {
        Node& parent = nodes_[step->node];
        Edge& edge = parent.edges[step->edge];
        ++parent.visits;
        ++edge.visits;
        perspective = -perspective;
        edge.value_sum += perspective;
    }
    return true;
}

} // namespace

MaterialPolicyValueEvaluator::MaterialPolicyValueEvaluator(std::int32_t scale_cp) : scale_cp_(scale_cp) {
    if (scale_cp < 1) {
        throw std::invalid_argument("material evaluator scale_cp must be at least 1");
    }
}

PolicyValueOutput MaterialPolicyValueEvaluator::evaluate(const Position& position,
                                                         const std::vector<Move>& legal_moves) {
    if (legal_moves.empty()) {
        throw std::invalid_argument("material evaluator requires at least one legal move");
    }
    PolicyValueOutput output;
    output.priors.assign(legal_moves.size(), 1.0 / static_cast<double>(legal_moves.size())); // 仮の値（#223）
    const kadoka::alpha_beta::MaterialEvaluator material;
    const double score = static_cast<double>(material.evaluate(position));
    output.value = std::clamp(score / static_cast<double>(scale_cp_), -1.0, 1.0); // 仮の値（#223）
    return output;
}

std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    const std::size_t last_space = sfen.rfind(' ');
    if (last_space == std::string::npos) {
        return sfen;
    }
    return sfen.substr(0, last_space);
}

GraphSearchResult run_graph_search(const Position& root, const GraphSearchBudget& budget,
                                   const GraphSearchConfig& config, PolicyValueEvaluator& evaluator) {
    if (budget.max_evals < 1) {
        throw std::invalid_argument("graph search max_evals must be at least 1");
    }
    if (budget.max_simulations < 1) {
        throw std::invalid_argument("graph search max_simulations must be at least 1");
    }
    if (!std::isfinite(config.c_puct) || config.c_puct < 0.0) {
        throw std::invalid_argument("graph search c_puct must be finite and non-negative");
    }

    GraphSearchResult result;
    const auto started = std::chrono::steady_clock::now();
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(root);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.stop = "terminal";
        return result;
    }
    if (generate_legal_moves(root).empty()) {
        result.stop = "no_legal_moves";
        return result;
    }

    Searcher searcher(budget, config, evaluator);
    double root_value = 0.0;
    if (!searcher.create_node(root, root_value)) {
        result.stop = searcher.stop_;
        result.stats = searcher.stats_;
        return result;
    }
    if (config.sharing == SharingMode::Graph) {
        searcher.index_.emplace(position_key(root), 0);
    }

    while (true) {
        if (searcher.stats_.simulations >= budget.max_simulations) {
            result.stop = "simulation_limit";
            break;
        }
        if (budget.time_limit && std::chrono::steady_clock::now() - started >= *budget.time_limit) {
            result.stop = "time_limit";
            break;
        }
        if (!searcher.simulate()) {
            result.stop = searcher.stop_;
            break;
        }
        ++searcher.stats_.simulations;
    }

    // 訪問回数が最大の手を選ぶ。同数なら事前確率が大きい手、さらに同点なら先頭の手
    const Node& root_node = searcher.nodes_[0];
    std::size_t best = 0;
    for (std::size_t i = 1; i < root_node.edges.size(); ++i) {
        const Edge& candidate = root_node.edges[i];
        const Edge& current = root_node.edges[best];
        if (candidate.visits > current.visits ||
            (candidate.visits == current.visits && candidate.prior > current.prior)) {
            best = i;
        }
    }
    result.has_move = !root_node.edges.empty();
    if (result.has_move) {
        const Edge& chosen = root_node.edges[best];
        result.best_move = chosen.move;
        result.root_value =
            chosen.visits > 0 ? std::clamp(chosen.value_sum / static_cast<double>(chosen.visits), -1.0, 1.0) : 0.0;
    }
    result.stats = searcher.stats_;
    result.stats.nodes = searcher.nodes_.size();
    return result;
}

SharingVerdict compare_sharing(const std::vector<Position>& positions, const GraphSearchBudget& budget,
                               const GraphSearchBudget& reference_budget, const GraphSearchConfig& config,
                               const std::function<std::unique_ptr<PolicyValueEvaluator>()>& make_evaluator) {
    if (positions.empty()) {
        throw std::invalid_argument("compare_sharing requires at least one position");
    }
    if (reference_budget.max_evals <= budget.max_evals) {
        throw std::invalid_argument("compare_sharing reference max_evals must exceed budget max_evals");
    }
    GraphSearchConfig tree_config = config;
    tree_config.sharing = SharingMode::Tree;
    GraphSearchConfig graph_config = config;
    graph_config.sharing = SharingMode::Graph;

    // 指し手が一致したかを、基準との比較として判定する
    const auto agrees = [](const GraphSearchResult& reference, const GraphSearchResult& candidate) {
        return reference.has_move && candidate.has_move && same_move(reference.best_move, candidate.best_move);
    };

    SharingVerdict verdict;
    for (const Position& position : positions) {
        std::unique_ptr<PolicyValueEvaluator> reference_evaluator = make_evaluator();
        std::unique_ptr<PolicyValueEvaluator> tree_evaluator = make_evaluator();
        std::unique_ptr<PolicyValueEvaluator> graph_evaluator = make_evaluator();
        if (!reference_evaluator || !tree_evaluator || !graph_evaluator) {
            throw std::invalid_argument("compare_sharing evaluator factory returned null");
        }
        SharingComparison comparison;
        comparison.sfen = position.to_sfen();
        comparison.reference = run_graph_search(position, reference_budget, tree_config, *reference_evaluator);
        comparison.tree = run_graph_search(position, budget, tree_config, *tree_evaluator);
        comparison.graph = run_graph_search(position, budget, graph_config, *graph_evaluator);

        const bool tree_ok = agrees(comparison.reference, comparison.tree);
        const bool graph_ok = agrees(comparison.reference, comparison.graph);
        verdict.tree_agreements += tree_ok ? 1 : 0;
        verdict.graph_agreements += graph_ok ? 1 : 0;
        if (tree_ok && !graph_ok) {
            RejectedEvidence evidence;
            evidence.sfen = comparison.sfen;
            evidence.tree_move = comparison.tree.has_move ? move_to_usi(comparison.tree.best_move) : "";
            evidence.graph_move = comparison.graph.has_move ? move_to_usi(comparison.graph.best_move) : "";
            evidence.reference_move = comparison.reference.has_move ? move_to_usi(comparison.reference.best_move) : "";
            evidence.reason = "木版が基準と一致した局面で、DAG版が基準と一致しなかった";
            verdict.rejected_evidence.push_back(evidence);
        }
        verdict.comparisons.push_back(std::move(comparison));
    }
    verdict.verdict = verdict.graph_agreements >= verdict.tree_agreements ? "adopted" : "rejected";
    return verdict;
}

} // namespace kadoka::shogi::graph_search
