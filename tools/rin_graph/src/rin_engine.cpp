#include "kadoka/rin_graph/rin_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/rin_graph/graph_builder.hpp"
#include "kadoka/rin_graph/relation_edges.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <vector>

namespace kadoka::shogi::rin {

namespace {

/* {
  "責務": { "policy_probabilities": "logit の列を softmax の確率にする" },
  "引数": { "logits": "空でない logit の列" },
  "戻り値": { "probabilities": "合計1の確率の列" }
}
*/
std::vector<double> policy_probabilities(const std::vector<float>& logits) {
    const float top = *std::max_element(logits.begin(), logits.end());
    std::vector<double> result;
    result.reserve(logits.size());
    double total = 0.0;
    for (const float logit : logits) {
        result.push_back(std::exp(static_cast<double>(logit - top)));
        total += result.back();
    }
    for (double& value : result)
        value /= total;
    return result;
}

/* {
  "責務": { "FullSearch": "1回の Full 探索の制限と計数を持つ negamax alpha-beta を行う" },
  "フィールド": {
    "gnn": "符号化器",
    "head": "方策と value の頭",
    "evaluate": "葉の value を返す着手器",
    "node_limit": "ノード数の上限（無ければ無制限）",
    "deadline": "時刻の上限（無ければ無制限）",
    "nodes": "展開した子局面の数",
    "stop": "制限に当たった理由（当たっていなければ空）"
  }
}
*/
struct FullSearch {
    const RelationalGnn& gnn;
    const GraphPolicyValueHead& head;
    const RinEngine& evaluate;
    std::optional<std::uint64_t> node_limit;
    std::optional<std::chrono::steady_clock::time_point> deadline;
    std::uint64_t nodes{0};
    std::string_view stop{};

    /* {
      "責務": { "ordered": "合法手を方策の logit の高い順に並べる（同点は元の順）" },
      "引数": { "position": "局面", "moves": "合法手" },
      "戻り値": { "moves": "並べ替えた合法手" }
    }
    */
    std::vector<Move> ordered(const Position& position, const std::vector<Move>& moves) const {
        const PositionGraph graph = build_full_graph(position);
        const std::vector<float> logits = head.score_moves(graph, gnn.encode(graph), moves);
        std::vector<std::size_t> order(moves.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t lhs, std::size_t rhs) { return logits[lhs] > logits[rhs]; });
        std::vector<Move> result;
        result.reserve(moves.size());
        for (const std::size_t index : order)
            result.push_back(moves[index]);
        return result;
    }

    /* {
      "責務": { "exhausted": "ノード数か時間の制限に当たったかを調べ、理由を記録する" },
      "戻り値": { "exhausted": "当たっていれば true" }
    }
    */
    bool exhausted() {
        if (node_limit && nodes >= *node_limit)
            stop = "node_limit";
        else if (deadline && std::chrono::steady_clock::now() >= *deadline)
            stop = "time_limit";
        return !stop.empty();
    }

    /* {
      "責務": { "negamax": "手番側から見た値を alpha-beta で返す" },
      "引数": { "position": "局面", "depth": "残りの深さ", "alpha": "下限", "beta": "上限" },
      "戻り値": { "value": "手番側の値。制限に当たった後の値は使わない" }
    }
    */
    double negamax(const Position& position, unsigned depth, double alpha, double beta) {
        if (depth == 0)
            return evaluate.value_for_mover(position);
        const std::vector<Move> moves = generate_legal_moves(position);
        if (moves.empty())
            return evaluate.value_for_mover(position);
        double best = -2.0;
        for (const Move& move : ordered(position, moves)) {
            if (exhausted())
                break;
            ++nodes;
            best = std::max(best, -negamax(position.after_move(move), depth - 1U, -beta, -alpha));
            alpha = std::max(alpha, best);
            if (alpha >= beta)
                break;
        }
        return best;
    }
};

/* {
  "責務": { "to_centipawn": "[-1,1] の値を表示用の整数の評価値にする" },
  "引数": { "value": "手番側の値" },
  "戻り値": { "score": "値を1000倍した整数（歩の価値とは対応しない）" }
}
*/
std::int32_t to_centipawn(double value) {
    return static_cast<std::int32_t>(std::lround(value * 1000.0));
}

} // namespace

/* {
  "責務": { "build_full_graph": "全8種の関係を持つグラフを作る" },
  "引数": { "position": "元になる局面" },
  "戻り値": { "graph": "基本の辺の後ろに関係辺を足したグラフ" }
}
*/
PositionGraph build_full_graph(const Position& position) {
    PositionGraph graph = build_position_graph(position);
    const std::vector<GraphEdge> relations = build_relation_edges(position, graph);
    graph.edges.insert(graph.edges.end(), relations.begin(), relations.end());
    return graph;
}

/* {
  "責務": { "rin_pure_presets": "Pure / Reference の4構成を固定の順で返す" },
  "処理": ["関係の順は Adjacent, Occupies, HandCanDrop, Attacks, Defends, SlidingRay, BlocksRay, KingRelation"],
  "戻り値": { "presets": "4構成" }
}
*/
const std::array<RinPreset, 4>& rin_pure_presets() {
    static const std::array<RinPreset, 4> presets{{
        {"pure_relational_gnn_v1", RinLayer::Raw, {true, true, true, true, true, true, true, true}},
        {"pure_attack_graph_v1", RinLayer::Raw, {false, true, false, true, true, false, false, false}},
        {"pure_graph_policy_value_v1", RinLayer::Integrated, {true, true, true, true, true, true, true, true}},
        {"pure_graph_guided_search_v1", RinLayer::Full, {true, true, true, true, true, true, true, true}},
    }};
    return presets;
}

/* {
  "責務": { "rin_config_from_preset": "機械名から着手器の設定を作る" },
  "引数": { "machine_name": "機械名" },
  "戻り値": { "config": "一致した設定。無ければ nullopt" }
}
*/
std::optional<RinConfig> rin_config_from_preset(std::string_view machine_name) {
    for (const RinPreset& preset : rin_pure_presets()) {
        if (preset.machine_name != machine_name)
            continue;
        RinConfig config;
        config.layer = preset.layer;
        config.gnn.relation_enabled = preset.relations;
        return config;
    }
    return std::nullopt;
}

/* {
  "責務": { "RinEngine": "設定から着手器を作る" },
  "引数": { "config": "着手器の設定" }
}
*/
RinEngine::RinEngine(RinConfig config)
    : config_(config), gnn_(config.gnn), head_(config.gnn.hidden_dim, config.gnn.seed, config.gnn.init_scale) {}

/* {
  "責務": { "name": "層を含む着手器の名前を返す" },
  "戻り値": { "name": "rin_raw / rin_integrated / rin_full" }
}
*/
std::string RinEngine::name() const {
    switch (config_.layer) {
    case RinLayer::Raw:
        return "rin_raw";
    case RinLayer::Integrated:
        return "rin_integrated";
    case RinLayer::Full:
        break;
    }
    return "rin_full";
}

/* {
  "責務": { "value_for_mover": "手番側から見た value を返す" },
  "処理": [
    "終局なら勝者に応じて 1 か -1 を返す",
    "それ以外は先手側の WDL の差を求め、後手番なら符号を反転する"
  ],
  "引数": { "position": "評価する局面" },
  "戻り値": { "value": "[-1, 1]" }
}
*/
double RinEngine::value_for_mover(const Position& position) const {
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.winner)
        return *terminal.winner == position.side_to_move() ? 1.0 : -1.0;
    const PositionGraph graph = build_full_graph(position);
    const std::array<float, 3> wdl = head_.value_wdl(graph, gnn_.encode(graph), config_.pooling);
    const double black = static_cast<double>(wdl[0]) - static_cast<double>(wdl[2]);
    return position.side_to_move() == Color::Black ? black : -black;
}

/* {
  "責務": { "search": "局面の着手を層の方式で選ぶ" },
  "引数": { "position": "局面", "limits": "制限" },
  "戻り値": { "result": "選んだ手と trace" }
}
*/
SearchResult RinEngine::search(const Position& position, const SearchLimits& limits) {
    SearchResult result;
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.action = EngineAction::Resign;
        result.score_cp = to_centipawn(-1.0);
        result.info = name() + " stop=no_legal_moves";
        return result;
    }
    const PositionGraph graph = build_full_graph(position);
    const std::vector<float> logits = head_.score_moves(graph, gnn_.encode(graph), moves);
    const auto top = static_cast<std::size_t>(std::max_element(logits.begin(), logits.end()) - logits.begin());
    result.best_move = moves[top];

    if (config_.layer == RinLayer::Raw) {
        result.score_cp = to_centipawn(value_for_mover(position));
        result.info = name() + " stop=policy";
        return result;
    }
    if (config_.layer == RinLayer::Integrated) {
        const std::vector<double> priors = policy_probabilities(logits);
        double best = 0.0;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            const double value = -value_for_mover(position.after_move(moves[i]));
            const double score = value + config_.policy_weight * priors[i];
            ++result.nodes;
            if (i == 0 || score > best) {
                best = score;
                result.best_move = moves[i];
                result.score_cp = to_centipawn(value);
            }
        }
        result.depth = 1;
        result.info = name() + " stop=one_ply";
        return result;
    }

    FullSearch search{gnn_, head_, *this, limits.node_limit, std::nullopt};
    if (limits.time_limit)
        search.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    const std::vector<Move> root = search.ordered(position, moves);
    const unsigned max_depth = limits.depth_limit.value_or(config_.default_depth);
    for (unsigned depth = 1; depth <= max_depth; ++depth) {
        double best = -2.0;
        Move best_move = root.front();
        for (const Move& move : root) {
            if (search.exhausted())
                break;
            ++search.nodes;
            const double value = -search.negamax(position.after_move(move), depth - 1U, -2.0, -best);
            if (search.stop.empty() && value > best) {
                best = value;
                best_move = move;
            }
        }
        if (!search.stop.empty())
            break;
        result.best_move = best_move;
        result.score_cp = to_centipawn(best);
        result.depth = depth;
    }
    result.nodes = search.nodes;
    result.info = name() + " stop=" + std::string(search.stop.empty() ? "depth_limit" : search.stop);
    return result;
}

} // namespace kadoka::shogi::rin
