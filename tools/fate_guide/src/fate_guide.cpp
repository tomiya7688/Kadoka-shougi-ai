#include "kadoka/fate/fate_guide.hpp"

#include <cmath>
#include <cstddef>
#include <queue>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::fate {

namespace {

/*
{
  "責務": "値が0以上の有限数であることを確かめる",
  "引数": { "value": "検査する値", "name": "エラー文に出す項目名" },
  "戻り値": "なし",
  "処理": ["負・NaN・無限大なら std::invalid_argument を送出する"]
}
*/
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は0以上の有限数である必要があります");
    }
}

/*
{
  "責務": "値が0以上1以下の有限数であることを確かめる",
  "引数": { "value": "検査する値", "name": "エラー文に出す項目名" },
  "戻り値": "なし",
  "処理": ["範囲外・NaN・無限大なら std::invalid_argument を送出する"]
}
*/
void require_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は0以上1以下の有限数である必要があります");
    }
}

/*
{
  "責務": "辺の前提と結果が節の範囲内で、仕様どおりの役割と値を持つかを確かめる",
  "引数": { "graph": "検査する因果グラフ" },
  "戻り値": "なし",
  "処理": [
    "節ごとの必要度・確からしさは0以上1以下、危険度と費用は0以上で有限であることを確かめる",
    "辺ごとに添字の範囲、自己参照の無さ、前提の役割、依存の強さを確かめる"
  ],
  "エラー": "仕様に反する時は std::invalid_argument を送出する"
}
*/
void validate_values(const FateGraph& graph) {
    for (const FateNode& node : graph.nodes) {
        require_unit(node.necessity, "necessity");
        require_non_negative(node.damage, "damage");
        require_unit(node.confidence, "confidence");
        require_non_negative(node.destroy_cost, "destroy_cost");
    }
    for (const FateEdge& edge : graph.edges) {
        if (edge.prerequisite >= graph.nodes.size() || edge.consequence >= graph.nodes.size()) {
            throw std::invalid_argument("辺の添字が節の範囲外です");
        }
        if (edge.prerequisite == edge.consequence) {
            throw std::invalid_argument("辺が自分自身を指しています");
        }
        if (graph.nodes[edge.prerequisite].role != NodeRole::Prerequisite) {
            throw std::invalid_argument("辺の前提は Prerequisite の節である必要があります");
        }
        require_unit(edge.dependency_strength, "dependency_strength");
    }
}

/*
{
  "責務": "辺を辿って循環が無いことを Kahn の方法で確かめる",
  "引数": { "graph": "辺の添字が検査済みの因果グラフ" },
  "戻り値": "なし",
  "処理": ["入次数0の節から順に取り除き、全ての節を取り除けなければ循環があると判定する"],
  "エラー": "循環がある時は std::invalid_argument を送出する"
}
*/
void validate_acyclic(const FateGraph& graph) {
    const std::size_t count = graph.nodes.size();
    std::vector<std::size_t> indegree(count, 0);
    std::vector<std::vector<std::size_t>> outgoing(count);
    for (const FateEdge& edge : graph.edges) {
        outgoing[edge.prerequisite].push_back(edge.consequence);
        ++indegree[edge.consequence];
    }
    std::queue<std::size_t> ready;
    for (std::size_t i = 0; i < count; ++i) {
        if (indegree[i] == 0) {
            ready.push(i);
        }
    }
    std::size_t removed = 0;
    while (!ready.empty()) {
        const std::size_t current = ready.front();
        ready.pop();
        ++removed;
        for (std::size_t next : outgoing[current]) {
            if (--indegree[next] == 0) {
                ready.push(next);
            }
        }
    }
    if (removed != count) {
        throw std::invalid_argument("因果グラフに循環があります");
    }
}

} // namespace

double criticality(double necessity, double damage, double shared_dependency, double confidence, double destroy_cost) {
    require_unit(necessity, "necessity");
    require_non_negative(damage, "damage");
    require_non_negative(shared_dependency, "shared_dependency");
    require_unit(confidence, "confidence");
    require_non_negative(destroy_cost, "destroy_cost");
    return necessity * damage * shared_dependency * confidence / (destroy_cost + kCriticalityEpsilon);
}

void validate_graph(const FateGraph& graph) {
    validate_values(graph);
    validate_acyclic(graph);
}

void check_budget(const FateGraph& graph, const FateBudget& budget) {
    if (graph.nodes.size() > budget.max_fate_nodes) {
        throw std::invalid_argument("節数が max_fate_nodes を超えています");
    }
    std::size_t future_count = 0;
    for (const FateNode& node : graph.nodes) {
        if (node.role == NodeRole::FutureEvent) {
            ++future_count;
        }
    }
    if (future_count > budget.max_future_lines) {
        throw std::invalid_argument("未来の目標数が max_future_lines を超えています");
    }
}

std::vector<std::size_t> shared_dependency_counts(const FateGraph& graph) {
    validate_graph(graph);
    const std::size_t count = graph.nodes.size();
    std::vector<std::vector<std::size_t>> outgoing(count);
    for (const FateEdge& edge : graph.edges) {
        outgoing[edge.prerequisite].push_back(edge.consequence);
    }

    std::vector<std::size_t> counts(count, 0);
    for (std::size_t start = 0; start < count; ++start) {
        if (graph.nodes[start].role != NodeRole::Prerequisite) {
            continue;
        }
        /* 同じ未来を二重に数えないように、到達済みの節を記録する */
        std::vector<bool> visited(count, false);
        std::queue<std::size_t> pending;
        visited[start] = true;
        pending.push(start);
        while (!pending.empty()) {
            const std::size_t current = pending.front();
            pending.pop();
            for (std::size_t next : outgoing[current]) {
                if (visited[next]) {
                    continue;
                }
                visited[next] = true;
                pending.push(next);
                if (graph.nodes[next].role == NodeRole::FutureEvent) {
                    ++counts[start];
                }
            }
        }
    }
    return counts;
}

std::vector<double> criticality_scores(const FateGraph& graph) {
    const std::vector<std::size_t> counts = shared_dependency_counts(graph);
    std::vector<double> scores(graph.nodes.size(), 0.0);
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        const FateNode& node = graph.nodes[i];
        if (node.role != NodeRole::Prerequisite) {
            continue;
        }
        scores[i] = criticality(node.necessity, node.damage, static_cast<double>(counts[i]), node.confidence,
                                node.destroy_cost);
    }
    return scores;
}

double fate_break_score(const FateGraph& before, const FateGraph& after) {
    if (before.nodes.size() != after.nodes.size()) {
        throw std::invalid_argument("before と after の節数が一致しません");
    }
    for (std::size_t i = 0; i < before.nodes.size(); ++i) {
        if (before.nodes[i].role != after.nodes[i].role) {
            throw std::invalid_argument("before と after の節の役割が一致しません");
        }
    }
    const std::vector<double> before_scores = criticality_scores(before);
    const std::vector<double> after_scores = criticality_scores(after);
    double total = 0.0;
    for (std::size_t i = 0; i < before.nodes.size(); ++i) {
        if (before.nodes[i].role == NodeRole::Prerequisite) {
            total += before_scores[i] - after_scores[i];
        }
    }
    return total;
}

FateSelection select_fate_break(const std::vector<CandidateFate>& candidates, std::optional<int> strength_floor_cp) {
    if (strength_floor_cp && *strength_floor_cp < 0) {
        throw std::invalid_argument("strength_floor_cp は0以上である必要があります");
    }
    FateSelection selection;
    if (candidates.empty()) {
        return selection;
    }
    int best_base = candidates.front().base_score;
    for (const CandidateFate& candidate : candidates) {
        if (!std::isfinite(candidate.fate_break_score)) {
            throw std::invalid_argument("fate_break_score は有限数である必要があります");
        }
        if (candidate.base_score > best_base) {
            best_base = candidate.base_score;
        }
    }
    /* 床の比較は桁あふれを避けるため long long で行う */
    const long long floor_base =
        strength_floor_cp ? static_cast<long long>(best_base) - *strength_floor_cp : static_cast<long long>(best_base);
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const CandidateFate& candidate = candidates[i];
        if (strength_floor_cp && static_cast<long long>(candidate.base_score) < floor_base) {
            continue;
        }
        ++selection.eligible_count;
        if (!best || candidate.fate_break_score > candidates[*best].fate_break_score) {
            best = i;
        }
    }
    selection.position = best;
    return selection;
}

} /* namespace kadoka::fate */
