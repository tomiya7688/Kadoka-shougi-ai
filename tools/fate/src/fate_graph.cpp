#include "kadoka/fate/fate_graph.hpp"

#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace kadoka::fate {

namespace {

/*
{
  "責務": {
    "require_unit": "値が有限かつ 0 以上 1 以下かを確認し、外れていれば invalid_argument を投げる"
  },
  "処理": [
    "1: 値が有限で 0 以上 1 以下かを確認する",
    "2: 外れていれば項目名を含む例外を投げる"
  ],
  "引数": {
    "value": "確認する値",
    "name": "項目名（エラー文に使う）"
  },
  "戻り値": ["なし"]
}
*/
void require_unit(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は 0 以上 1 以下の有限値であること");
}

/*
{
  "責務": {
    "require_non_negative": "値が有限かつ 0 以上かを確認し、外れていれば invalid_argument を投げる"
  },
  "処理": [
    "1: 値が有限で 0 以上かを確認する",
    "2: 外れていれば項目名を含む例外を投げる"
  ],
  "引数": {
    "value": "確認する値",
    "name": "項目名（エラー文に使う）"
  },
  "戻り値": ["なし"]
}
*/
void require_non_negative(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " は 0 以上の有限値であること");
}

} // namespace

/*
{
  "責務": {
    "build_fate_graph": "未来と前提の入力から、予算内の共有依存グラフを作る"
  },
  "処理": [
    "1: 前提の識別子・信頼度・費用を検証する（重複と範囲外は拒否）",
    "2: 未来の値・信頼度・経路を検証する（空の経路と未知の前提キーは拒否）",
    "3: line_index が K 未満の未来だけを残す",
    "4: 残った未来の経路が参照する前提だけを入力の順に集める",
    "5: 先頭 N 個を予算内、残りを予算外として前提を載せる",
    "6: 未来ごとに前提の経路の割合を辺にする"
  ],
  "引数": {
    "input": "未来と前提の入力",
    "budget": "予算（K 本の線と N 個の前提）"
  },
  "戻り値": {
    "graph": "予算内の FateGraph"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "前提キーが空・重複、信頼度や費用が範囲外、未来の値が範囲外、経路が空、経路内に重複キー、未知の前提キーを含む"
  },
  "補足": ["入力の順は呼び出し側の優先順位として扱う。順序を変えると予算外になる前提が変わる"]
}
*/
FateGraph build_fate_graph(const FateBuildInput& input, const FateBudget& budget) {
    // 前提の検証（キーの重複と範囲外を拒否する）
    std::unordered_map<std::string, const PrerequisiteInput*> by_key;
    for (const auto& p : input.prerequisites) {
        if (p.key.empty())
            throw std::invalid_argument("前提キーは空でないこと");
        if (by_key.count(p.key) != 0)
            throw std::invalid_argument("前提キーが重複している: " + p.key);
        require_unit(p.confidence, "prerequisite.confidence");
        require_non_negative(p.destroy_cost, "prerequisite.destroy_cost");
        by_key.emplace(p.key, &p);
    }

    // 未来の検証と、K 本の線の範囲に入る未来の選別
    std::vector<const FutureEvent*> kept;
    std::unordered_set<std::string> referenced;
    std::unordered_set<std::string> event_ids;
    for (const auto& e : input.events) {
        if (e.id.empty())
            throw std::invalid_argument("未来の識別子は空でないこと");
        if (!event_ids.insert(e.id).second)
            throw std::invalid_argument("未来の識別子が重複している: " + e.id);
        require_non_negative(e.value, "event.value");
        require_unit(e.confidence, "event.confidence");
        if (e.routes.empty())
            throw std::invalid_argument("未来の経路は1つ以上あること: " + e.id);
        for (const auto& route : e.routes) {
            if (route.empty())
                throw std::invalid_argument("経路は空でないこと: " + e.id);
            std::unordered_set<std::string> seen;
            for (const auto& key : route) {
                if (!seen.insert(key).second)
                    throw std::invalid_argument("経路内に重複した前提キーがある: " + e.id);
                if (by_key.count(key) == 0)
                    throw std::invalid_argument("未知の前提キーを参照している: " + key);
            }
        }
        if (e.line_index < budget.max_opponent_lines) {
            kept.push_back(&e);
            for (const auto& route : e.routes)
                for (const auto& key : route)
                    referenced.insert(key);
        }
    }

    FateGraph graph;

    // 前提を入力の順に載せ、先頭 N 個を予算内にする
    std::size_t placed = 0;
    for (const auto& p : input.prerequisites) {
        if (referenced.count(p.key) == 0)
            continue;
        FateNode node;
        node.key = p.key;
        node.type = p.type;
        node.evidence = p.evidence;
        node.confidence = p.confidence;
        node.destroy_cost = p.destroy_cost;
        node.budget_excluded = placed >= budget.max_fate_nodes;
        ++placed;
        graph.nodes.push_back(node);
    }

    // 未来と辺（前提ごとに、経路のうち含む割合）
    for (const FutureEvent* e : kept) {
        graph.events.push_back(*e);
        std::map<std::string, std::size_t> count;
        for (const auto& route : e->routes)
            for (const auto& key : route)
                ++count[key];
        for (const auto& [key, c] : count) {
            FateEdge edge;
            edge.prerequisite = key;
            edge.event_id = e->id;
            edge.dependency_strength = static_cast<double>(c) / static_cast<double>(e->routes.size());
            graph.edges.push_back(edge);
        }
    }
    return graph;
}

/*
{
  "責務": {
    "graph_stats": "FateGraph の大きさを数える（テレメトリ用）"
  },
  "処理": [
    "1: 未来・前提・辺の数を数える",
    "2: 予算外の前提の数を数える",
    "3: 2つ以上の未来に現れる前提の数を数える"
  ],
  "引数": {
    "graph": "対象の FateGraph"
  },
  "戻り値": {
    "stats": "グラフの大きさ"
  },
  "副作用": {},
  "エラー": {}
}
*/
FateGraphStats graph_stats(const FateGraph& graph) {
    FateGraphStats stats;
    stats.events = graph.events.size();
    stats.nodes = graph.nodes.size();
    stats.edges = graph.edges.size();
    for (const auto& node : graph.nodes)
        if (node.budget_excluded)
            ++stats.budget_excluded_nodes;

    // 未来の数が2以上の前提を数える
    std::map<std::string, std::size_t> dependents;
    for (const auto& edge : graph.edges)
        ++dependents[edge.prerequisite];
    for (const auto& [key, n] : dependents)
        if (n >= 2)
            ++stats.shared_nodes;
    return stats;
}

} // namespace kadoka::fate
