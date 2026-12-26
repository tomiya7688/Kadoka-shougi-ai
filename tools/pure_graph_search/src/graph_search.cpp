#include "kadoka/graph_search/graph_search.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace kadoka::graph_search {
namespace {

/* {
  "責務": "ノードや辺が未設定であることを表す番号",
  "補足": "ノード番号の最大値を未設定の印として使う"
} */
constexpr std::size_t kNoNode = static_cast<std::size_t>(-1);

/* {
  "責務": "A/B の regret 比較で許す誤差",
  "補足": "浮動小数の丸め誤差だけを許す値。仮の値（#223）。実局面の値域で妥当かは未確認（依存: 番号未確認）"
} */
constexpr double kRegretTolerance = 1e-12; // 仮の値（#223）

/* {
  "責務": "合法手が無い（探索できない）根の regret の値",
  "補足": "値域 [-1, 1] の最大の差に一致する"
} */
constexpr double kNoMoveRegret = 2.0;

/* {
  "責務": "探索木の辺。着手番号、着手後の局面、子ノードの番号を保持する",
  "フィールド": {
    "move": "局面内の合法手の番号",
    "state": "着手後の局面の識別子",
    "child": "子ノードの番号（未訪問なら kNoNode）"
  }
} */
struct Edge {
    std::uint32_t move = 0;
    StateKey state = 0;
    std::size_t child = kNoNode;
};

/* {
  "責務": "探索木のノード。局面の統計と展開済みの辺を保持する",
  "フィールド": {
    "state": "局面の識別子",
    "terminal": "終局局面か",
    "expanded": "辺を展開して評価したか",
    "visits": "訪問回数（逆伝播の回数）",
    "value_sum": "手番側の視点の値の合計",
    "edges": "展開した辺の一覧"
  }
} */
struct Node {
    StateKey state = 0;
    bool terminal = false;
    bool expanded = false;
    std::uint64_t visits = 0;
    double value_sum = 0.0;
    std::vector<Edge> edges;
};

/* {
  "責務": "1回の探索を実行する。木版では経路ごとにノードを作り、graph版では局面ごとに1つのノードを共有する",
  "処理": [
    "根のノードを作る",
    "予算が尽きるまで反復する（選択、必要なら展開と評価、逆伝播）",
    "根の統計から最善手を決める"
  ],
  "フィールド": {
    "game_": "探索対象のゲーム",
    "mode_": "探索方式",
    "budget_": "予算",
    "config_": "設定",
    "nodes_": "ノードの一覧（番号は作成順）",
    "index_by_state_": "graph版の局面からノード番号への対応",
    "evaluated_states_": "評価した相異なる局面",
    "iterations_": "完了した反復回数",
    "evaluations_": "評価回数",
    "duplicate_evaluations_": "重複評価の回数",
    "start_": "探索の開始時刻"
  }
} */
class Searcher {
  public:
    using Clock = std::chrono::steady_clock;

    /* {
      "責務": "探索の対象と予算を受け取って探索器を作る",
      "引数": {
        "game": "探索対象のゲーム",
        "mode": "探索方式",
        "budget": "予算",
        "config": "設定"
      },
      "副作用": "開始時刻を記録する",
      "エラー": []
    } */
    Searcher(const Game& game, SharingMode mode, const SearchBudget& budget, const SearchConfig& config)
        : game_(game), mode_(mode), budget_(budget), config_(config), start_(Clock::now()) {}

    /* {
      "責務": "予算が尽きるまで反復し、結果を作る",
      "戻り値": "探索の結果",
      "処理": ["根を作る", "予算内で反復する", "結果を組み立てる"],
      "副作用": "ノードと評価の記録を増やす",
      "エラー": "Game の契約違反は std::logic_error"
    } */
    SearchResult run() {
        create_node(game_.root());
        StopReason reason = StopReason::kIterations;
        while (!exhausted(reason)) {
            iterate();
        }
        return build_result(reason);
    }

  private:
    /* {
      "責務": "予算が尽きたかを調べ、尽きた理由を返す",
      "引数": { "reason": "尽きた理由の記録先" },
      "戻り値": "尽きていればtrue",
      "処理": ["反復、評価、ノード、時間の順に上限を調べる"],
      "副作用": "reason を書き換える",
      "エラー": []
    } */
    bool exhausted(StopReason& reason) const {
        if (iterations_ >= budget_.max_iterations) {
            reason = StopReason::kIterations;
            return true;
        }
        if (budget_.max_evaluations > 0 && evaluations_ >= budget_.max_evaluations) {
            reason = StopReason::kEvaluations;
            return true;
        }
        if (budget_.max_nodes > 0 && nodes_.size() >= budget_.max_nodes) {
            reason = StopReason::kNodes;
            return true;
        }
        if (budget_.max_milliseconds > 0.0 && elapsed_ms() >= budget_.max_milliseconds) {
            reason = StopReason::kTime;
            return true;
        }
        return false;
    }

    /* {
      "責務": "開始からの経過時間をミリ秒で返す",
      "戻り値": "経過時間（ミリ秒）",
      "副作用": [],
      "エラー": []
    } */
    double elapsed_ms() const {
        return std::chrono::duration<double, std::milli>(Clock::now() - start_).count();
    }

    /* {
      "責務": "局面に対応するノードを返す。木版では必ず新しいノードを作り、graph版では既存のノードを共有する",
      "引数": { "state": "局面の識別子" },
      "戻り値": "ノードの番号",
      "処理": [
        "graph版で既存のノードがあればその番号を返す",
        "無ければノードを作り、終局かを記録する"
      ],
      "副作用": "ノードを増やし、graph版では対応表を更新する",
      "エラー": []
    } */
    std::size_t create_node(StateKey state) {
        if (mode_ == SharingMode::kGraph) {
            const auto found = index_by_state_.find(state);
            if (found != index_by_state_.end()) {
                return found->second;
            }
        }
        const std::size_t index = nodes_.size();
        Node node;
        node.state = state;
        node.terminal = game_.is_terminal(state);
        nodes_.push_back(std::move(node));
        if (mode_ == SharingMode::kGraph) {
            index_by_state_.emplace(state, index);
        }
        return index;
    }

    /* {
      "責務": "非終局のノードの合法手を展開し、局面を1回評価する",
      "引数": { "index": "展開するノードの番号（非終局）" },
      "戻り値": "評価値（手番側の視点）",
      "処理": [
        "合法手を列挙し、合法手が無ければ例外にする",
        "辺を作り、展開済みにする",
        "評価回数を増やし、既に評価した局面なら重複評価を増やす",
        "局面を評価する"
      ],
      "副作用": "辺と評価の記録を増やす",
      "エラー": "合法手が無い非終局局面は std::logic_error"
    } */
    double expand(std::size_t index) {
        const StateKey state = nodes_[index].state;
        const std::vector<ChildEdge> children = game_.children(state);
        if (children.empty()) {
            throw std::logic_error("非終局局面に合法手が無い（Game の契約違反）");
        }
        std::vector<Edge> edges;
        edges.reserve(children.size());
        for (const ChildEdge& child : children) {
            Edge edge;
            edge.move = child.move;
            edge.state = child.child;
            edges.push_back(edge);
        }
        nodes_[index].edges = std::move(edges);
        nodes_[index].expanded = true;
        ++evaluations_;
        if (!evaluated_states_.insert(state).second) {
            ++duplicate_evaluations_;
        }
        return game_.evaluate(state);
    }

    /* {
      "責務": "展開済みのノードで、UCB の値が最も大きい辺を選ぶ",
      "引数": { "index": "選ぶ親ノードの番号（展開済み）" },
      "戻り値": "選んだ辺の番号",
      "処理": [
        "未訪問の辺があれば番号が最小のものを選ぶ",
        "全て訪問済みなら、子の平均値（親の視点）と探索項の和が最大の辺を選ぶ（同点は番号の小さい方）"
      ],
      "副作用": [],
      "エラー": []
    } */
    std::size_t select_edge(std::size_t index) const {
        const Node& node = nodes_[index];
        const double log_parent = std::log(static_cast<double>(std::max<std::uint64_t>(node.visits, 1)));
        std::size_t best = 0;
        double best_score = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < node.edges.size(); ++i) {
            const Edge& edge = node.edges[i];
            if (edge.child == kNoNode || nodes_[edge.child].visits == 0) {
                return i;
            }
            const Node& child = nodes_[edge.child];
            const double visits = static_cast<double>(child.visits);
            const double mean = -child.value_sum / visits;
            const double score = mean + config_.exploration * std::sqrt(log_parent / visits);
            if (score > best_score) {
                best_score = score;
                best = i;
            }
        }
        return best;
    }

    /* {
      "責務": "根から葉まで1経路を選び、葉の値を経路に沿って逆伝播する（1反復）",
      "処理": [
        "根から、終局なら終局値、未展開なら展開して評価した値で止める",
        "展開済みなら辺を選び、未作成の子ノードを作る",
        "経路の循環を調べる",
        "経路の全ノードの訪問回数と値の合計を更新し、符号を反転しながら遡る"
      ],
      "副作用": "ノード、辺、統計、評価の記録を更新する",
      "エラー": "循環を含むグラフは std::logic_error"
    } */
    void iterate() {
        std::vector<std::size_t> path{0};
        std::size_t current = 0;
        double leaf_value = 0.0;
        while (true) {
            if (nodes_[current].terminal) {
                leaf_value = game_.terminal_value(nodes_[current].state);
                break;
            }
            if (!nodes_[current].expanded) {
                leaf_value = expand(current);
                break;
            }
            const std::size_t edge_index = select_edge(current);
            if (nodes_[current].edges[edge_index].child == kNoNode) {
                const StateKey child_state = nodes_[current].edges[edge_index].state;
                const std::size_t child = create_node(child_state);
                nodes_[current].edges[edge_index].child = child;
            }
            current = nodes_[current].edges[edge_index].child;
            if (std::find(path.begin(), path.end(), current) != path.end()) {
                throw std::logic_error("循環を含むグラフ（Game の契約違反）");
            }
            path.push_back(current);
        }
        ++iterations_;
        double value = leaf_value;
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            Node& node = nodes_[*it];
            ++node.visits;
            node.value_sum += value;
            value = -value;
        }
    }

    /* {
      "責務": "探索の記録から結果を組み立てる",
      "引数": { "reason": "探索を止めた理由" },
      "戻り値": "探索の結果",
      "処理": [
        "根の合法手ごとに訪問回数と平均値を集める",
        "訪問回数が最大の手（同点は番号が小さい方）を最善手にする",
        "ノード数と辺の数を数える"
      ],
      "副作用": [],
      "エラー": []
    } */
    SearchResult build_result(StopReason reason) const {
        SearchResult result;
        result.mode = mode_;
        result.stop_reason = reason;
        result.iterations = iterations_;
        result.evaluations = evaluations_;
        result.duplicate_evaluations = duplicate_evaluations_;
        result.unique_states_evaluated = evaluated_states_.size();
        result.node_count = nodes_.size();
        result.elapsed_ms = elapsed_ms();
        for (const Node& node : nodes_) {
            result.edge_count += node.edges.size();
        }
        const Node& root = nodes_[0];
        std::uint64_t best_visits = 0;
        for (const Edge& edge : root.edges) {
            RootMove move;
            move.move = edge.move;
            move.child = edge.state;
            if (edge.child != kNoNode && nodes_[edge.child].visits > 0) {
                const Node& child = nodes_[edge.child];
                move.visits = child.visits;
                move.mean_value = -child.value_sum / static_cast<double>(child.visits);
            }
            if (!result.has_move || move.visits > best_visits) {
                result.has_move = true;
                best_visits = move.visits;
                result.best_move = move.move;
                result.best_child = move.child;
            }
            result.root_moves.push_back(move);
        }
        return result;
    }

    const Game& game_;
    SharingMode mode_;
    SearchBudget budget_;
    SearchConfig config_;
    Clock::time_point start_;
    std::vector<Node> nodes_;
    std::unordered_map<StateKey, std::size_t> index_by_state_;
    std::unordered_set<StateKey> evaluated_states_;
    std::uint64_t iterations_ = 0;
    std::uint64_t evaluations_ = 0;
    std::uint64_t duplicate_evaluations_ = 0;
};

/* {
  "責務": "予算と設定が探索できる値かを検証する",
  "引数": { "budget": "予算", "config": "設定" },
  "処理": [
    "max_iterations が0なら例外にする",
    "max_milliseconds が負または非有限なら例外にする",
    "exploration が負または非有限なら例外にする"
  ],
  "戻り値": "なし",
  "副作用": [],
  "エラー": "不正な値は std::invalid_argument"
} */
void validate(const SearchBudget& budget, const SearchConfig& config) {
    if (budget.max_iterations == 0) {
        throw std::invalid_argument("max_iterations は1以上が必要");
    }
    if (!(budget.max_milliseconds >= 0.0) || !std::isfinite(budget.max_milliseconds)) {
        throw std::invalid_argument("max_milliseconds は0以上の有限値が必要");
    }
    if (!(config.exploration >= 0.0) || !std::isfinite(config.exploration)) {
        throw std::invalid_argument("exploration は0以上の有限値が必要");
    }
}

/* {
  "責務": "探索方式の名前を返す（記録用）",
  "引数": { "mode": "探索方式" },
  "戻り値": "tree または graph",
  "副作用": [],
  "エラー": []
} */
const char* mode_name(SharingMode mode) {
    return mode == SharingMode::kTree ? "tree" : "graph";
}

/* {
  "責務": "停止理由の名前を返す（記録用）",
  "引数": { "reason": "停止理由" },
  "戻り値": "記録に使う英字の名前",
  "副作用": [],
  "エラー": []
} */
const char* stop_name(StopReason reason) {
    switch (reason) {
    case StopReason::kIterations:
        return "iterations";
    case StopReason::kEvaluations:
        return "evaluations";
    case StopReason::kNodes:
        return "nodes";
    case StopReason::kTime:
        return "time";
    }
    return "unknown";
}

/* {
  "責務": "1方式分の測定値を記録用の key=value の列にして追記する",
  "引数": {
    "out": "追記先",
    "prefix": "項目名の接頭辞（tree または graph）",
    "result": "探索の結果",
    "regret": "最善手の regret"
  },
  "処理": ["各測定値を prefix_項目=値 の形で空白区切りに追記する"],
  "副作用": "out を書き換える",
  "エラー": []
} */
void append_mode(std::ostringstream& out, const std::string& prefix, const SearchResult& result, double regret) {
    out << " " << prefix << "_stop=" << stop_name(result.stop_reason) << " " << prefix
        << "_iterations=" << result.iterations << " " << prefix << "_evaluations=" << result.evaluations << " "
        << prefix << "_duplicate_evaluations=" << result.duplicate_evaluations << " " << prefix
        << "_unique_states=" << result.unique_states_evaluated << " " << prefix << "_nodes=" << result.node_count << " "
        << prefix << "_edges=" << result.edge_count << " " << prefix << "_regret=" << regret << " " << prefix
        << "_elapsed_ms=" << result.elapsed_ms;
}

} // namespace

ExactSolver::ExactSolver(const Game& game) : game_(game) {}

double ExactSolver::value(StateKey state) {
    const auto found = memo_.find(state);
    if (found != memo_.end()) {
        return found->second;
    }
    double result = 0.0;
    if (game_.is_terminal(state)) {
        result = game_.terminal_value(state);
    } else {
        const std::vector<ChildEdge> children = game_.children(state);
        if (children.empty()) {
            throw std::logic_error("非終局局面に合法手が無い（Game の契約違反）");
        }
        result = -std::numeric_limits<double>::infinity();
        for (const ChildEdge& child : children) {
            result = std::max(result, -value(child.child));
        }
    }
    memo_[state] = result;
    return result;
}

SearchResult run_search(const Game& game, SharingMode mode, const SearchBudget& budget, const SearchConfig& config) {
    validate(budget, config);
    Searcher searcher(game, mode, budget, config);
    return searcher.run();
}

std::vector<std::string> judge_ab(const SearchResult& tree, const SearchResult& graph, double tree_regret,
                                  double graph_regret) {
    std::vector<std::string> reasons;
    if (graph.evaluations > tree.evaluations) {
        reasons.push_back("NN評価回数が木版より多い");
    }
    if (graph.node_count > tree.node_count) {
        reasons.push_back("ノード数（memory）が木版より多い");
    }
    if (graph.duplicate_evaluations > tree.duplicate_evaluations) {
        reasons.push_back("同一局面の重複評価が木版より多い");
    }
    if (graph_regret > tree_regret + kRegretTolerance) {
        reasons.push_back("探索品質（regret）が木版より悪い");
    }
    return reasons;
}

std::vector<std::string> budget_use_notes(const SearchResult& tree, const SearchResult& graph) {
    std::vector<std::string> notes;
    if (tree.stop_reason != graph.stop_reason) {
        notes.push_back(std::string("停止理由が違う（木版: ") + stop_name(tree.stop_reason) +
                        "、graph版: " + stop_name(graph.stop_reason) + "）");
    }
    if (tree.iterations != graph.iterations) {
        notes.push_back("完了した反復回数が違う");
    }
    return notes;
}

AbReport run_ab(const Game& game, const SearchBudget& budget, const SearchConfig& config) {
    validate(budget, config);
    AbReport report;
    report.tree = run_search(game, SharingMode::kTree, budget, config);
    report.graph = run_search(game, SharingMode::kGraph, budget, config);
    ExactSolver solver(game);
    report.exact_root_value = solver.value(game.root());

    const auto regret_of = [&solver, &report](const SearchResult& result) {
        if (!result.has_move) {
            return kNoMoveRegret;
        }
        /* 根の値は max(-value(child)) なので、選んだ手の regret は root + value(child) になる。 */
        return std::max(0.0, report.exact_root_value + solver.value(result.best_child));
    };
    report.tree_regret = regret_of(report.tree);
    report.graph_regret = regret_of(report.graph);
    report.reasons = judge_ab(report.tree, report.graph, report.tree_regret, report.graph_regret);
    report.rejected = !report.reasons.empty();
    return report;
}

std::string format_evidence_line(const std::string& case_name, const AbReport& report) {
    std::ostringstream out;
    out << "case=" << case_name << " verdict=" << (report.rejected ? "rejected" : "accepted")
        << " exact_root=" << report.exact_root_value;
    append_mode(out, mode_name(report.tree.mode), report.tree, report.tree_regret);
    append_mode(out, mode_name(report.graph.mode), report.graph, report.graph_regret);
    out << " reasons=";
    if (report.reasons.empty()) {
        out << "none";
    } else {
        for (std::size_t i = 0; i < report.reasons.size(); ++i) {
            out << (i == 0 ? "" : ";") << report.reasons[i];
        }
    }
    return out.str();
}

/* {
  "責務": "1行の evidence を追記専用のファイルへ末尾に加える",
  "引数": {
    "path": "保存先のファイルパス",
    "line": "改行を含まない1行"
  },
  "戻り値": "なし",
  "副作用": ["path の末尾に line と改行を書く"],
  "エラー": "不正な引数は std::invalid_argument、I/O 失敗は std::runtime_error"
} */
void append_evidence_line(const std::string& path, const std::string& line) {
    if (path.empty()) {
        throw std::invalid_argument("evidence の保存先が空です");
    }
    if (line.find('\n') != std::string::npos || line.find('\r') != std::string::npos) {
        throw std::invalid_argument("evidence の行に改行を含めることはできません");
    }
    std::ofstream out(path, std::ios::app);
    if (!out) {
        throw std::runtime_error("evidence のファイルを開けません: " + path);
    }
    out << line << '\n';
    out.flush();
    if (!out) {
        throw std::runtime_error("evidence のファイルへ書けません: " + path);
    }
}

} // namespace kadoka::graph_search
