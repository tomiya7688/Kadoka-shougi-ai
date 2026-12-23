#include "kadoka/pure_seismic/seismic_radar.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace kadoka::pure_seismic {
namespace {

/* {
  "責務": { "IsNonNegativeFinite": "値が 0 以上の有限値かを判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "0 以上の有限値なら true" }
}
*/
bool IsNonNegativeFinite(double value) {
    return std::isfinite(value) && value >= 0.0;
}

/* {
  "責務": { "IsUnitInterval": "値が 0 以上 1 以下の有限値かを判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "0 以上 1 以下の有限値なら true" }
}
*/
bool IsUnitInterval(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": { "Outgoing": "支えノードから依存ノードへの辺1本の向きと係数を表す" },
  "フィールド": {
    "dependent": "依存側ノードの添字",
    "coupling": "伝達係数"
  }
}
*/
struct Outgoing {
    std::size_t dependent = 0;
    double coupling = 0.0;
};

/* {
  "責務": { "BuildOutgoing": "辺一覧から、支えノードごとの出辺一覧を作る" },
  "処理": [
    "ノード数と同じ大きさの出辺一覧を作る",
    "各辺を支えノードの出辺へ追加する",
    "各出辺を依存ノードの添字の昇順に並べ、探索順を決定的にする"
  ],
  "引数": { "graph": "検査済みの構造グラフ" },
  "戻り値": { "outgoing": "ノードごとの出辺一覧" }
}
*/
std::vector<std::vector<Outgoing>> BuildOutgoing(const StructuralGraph& graph) {
    std::vector<std::vector<Outgoing>> outgoing(graph.nodes.size());
    for (const StructuralEdge& edge : graph.edges) {
        outgoing[edge.support].push_back(Outgoing{edge.dependent, edge.coupling});
    }
    for (std::vector<Outgoing>& list : outgoing) {
        std::sort(list.begin(), list.end(),
                  [](const Outgoing& a, const Outgoing& b) { return a.dependent < b.dependent; });
    }
    return outgoing;
}

/* {
  "責務": { "PropagateWithOutgoing": "出辺一覧を使って震源から有界の段数だけダメージを伝播させる（PropagateShock の本体）" },
  "処理": [
    "震源を訪問済みにし、現在の段のダメージを保持する",
    "各段で出辺ごとに伝達量（ダメージ × 係数 × (1 - 依存側の stability)）を計算し、同じ地点へは最大値を採る",
    "訪問済みの地点は無視し、次の段の地点を添字の昇順に確定する",
    "段数上限まで繰り返す"
  ],
  "引数": {
    "graph": "検査済みの構造グラフ",
    "outgoing": "BuildOutgoing の結果",
    "source": "震源の添字",
    "local_damage": "震源の局所ダメージ",
    "max_depth": "段数の上限"
  },
  "戻り値": { "result": "局所・伝播ダメージ、増幅率、伝播の深さと広がり" }
}
*/
SeismicResult PropagateWithOutgoing(const StructuralGraph& graph, const std::vector<std::vector<Outgoing>>& outgoing,
                                    std::size_t source, double local_damage, std::size_t max_depth) {
    SeismicResult result;
    result.local_damage = local_damage;

    /* 震源が0なら伝播させる意味がない */
    if (local_damage <= 0.0 || max_depth == 0) {
        result.amplification = local_damage > 0.0 ? 1.0 : 0.0;
        return result;
    }

    const std::size_t node_count = graph.nodes.size();
    /* 一度ダメージを受けた地点は再び扱わない（循環と無限伝播の防止） */
    std::vector<bool> visited(node_count, false);
    visited[source] = true;
    std::vector<std::pair<std::size_t, double>> frontier{{source, local_damage}};

    for (std::size_t depth = 1; depth <= max_depth && !frontier.empty(); ++depth) {
        /* この段で各地点に届く伝達量の最大値 */
        std::vector<double> pending(node_count, 0.0);
        std::vector<std::size_t> touched;
        for (const auto& [node, damage] : frontier) {
            for (const Outgoing& edge : outgoing[node]) {
                if (visited[edge.dependent]) {
                    continue;
                }
                const double transmitted = damage * edge.coupling * (1.0 - graph.nodes[edge.dependent].stability);
                if (transmitted <= 0.0) {
                    continue;
                }
                if (pending[edge.dependent] == 0.0) {
                    touched.push_back(edge.dependent);
                }
                pending[edge.dependent] = std::max(pending[edge.dependent], transmitted);
            }
        }

        std::sort(touched.begin(), touched.end());
        frontier.clear();
        for (const std::size_t node : touched) {
            visited[node] = true;
            result.propagated_damage += pending[node];
            frontier.emplace_back(node, pending[node]);
        }
        if (!touched.empty()) {
            result.propagation_depth = depth;
            result.propagation_breadth += touched.size();
        }
    }

    result.amplification = (local_damage + result.propagated_damage) / local_damage;
    return result;
}

/* {
  "責務": { "ExtendFaultPath": "高脆弱地点の経路を深さ優先で延ばし、極大の経路を断層として記録する" },
  "処理": [
    "経路の末尾から、まだ経路に含まれない高脆弱な依存先へ延ばす",
    "段数上限に達したか延ばせなくなった経路で、2ノード以上なら記録する"
  ],
  "引数": {
    "outgoing": "BuildOutgoing の結果",
    "hot": "地点ごとの高脆弱フラグ",
    "max_nodes": "経路のノード数の上限（max_depth + 1）",
    "path": "現在の経路（呼び出しごとに末尾を追加・削除する）",
    "on_path": "経路に含まれる地点のフラグ",
    "lines": "記録先の断層一覧"
  }
}
*/
void ExtendFaultPath(const std::vector<std::vector<Outgoing>>& outgoing, const std::vector<bool>& hot,
                     std::size_t max_nodes, std::vector<std::size_t>& path, std::vector<bool>& on_path,
                     std::vector<FaultLine>& lines) {
    bool extended = false;
    if (path.size() < max_nodes) {
        for (const Outgoing& edge : outgoing[path.back()]) {
            if (!hot[edge.dependent] || on_path[edge.dependent]) {
                continue;
            }
            extended = true;
            path.push_back(edge.dependent);
            on_path[edge.dependent] = true;
            ExtendFaultPath(outgoing, hot, max_nodes, path, on_path, lines);
            on_path[edge.dependent] = false;
            path.pop_back();
        }
    }
    /* 延ばせない経路のうち、2ノード以上のものだけを断層とする */
    if (!extended && path.size() >= 2) {
        lines.push_back(FaultLine{path});
    }
}

/* {
  "責務": { "ValidateSample": "1地点分の probe の集合が仕様内か検査する" },
  "処理": [
    "probe の個数が 1 以上 kMaxProbesPerSquare 以下か確認する",
    "probe の種類が固定順に厳密増加しているか確認する",
    "各局所ダメージが 0 以上の有限値か確認する"
  ],
  "引数": { "sample": "検査する地点の probe 集合" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "個数・順序・値が仕様外のとき" }
}
*/
void ValidateSample(const SquareProbeSample& sample) {
    if (sample.probes.empty() || sample.probes.size() > kMaxProbesPerSquare) {
        throw std::invalid_argument("probe の個数が範囲外です");
    }
    for (std::size_t i = 0; i < sample.probes.size(); ++i) {
        const ProbeSample& probe = sample.probes[i];
        if (!IsNonNegativeFinite(probe.local_damage)) {
            throw std::invalid_argument("局所ダメージは 0 以上の有限値が必要です");
        }
        /* 固定順（ProbeKind の昇順）から外れていれば不正 */
        if (i > 0 && static_cast<std::uint8_t>(probe.kind) <= static_cast<std::uint8_t>(sample.probes[i - 1].kind)) {
            throw std::invalid_argument("probe は固定順（ProbeKind の昇順）で重複なく並べてください");
        }
    }
}

} // namespace

void ValidateGraph(const StructuralGraph& graph) {
    for (const StructuralNode& node : graph.nodes) {
        if (!IsUnitInterval(node.stability)) {
            throw std::invalid_argument("stability は 0 以上 1 以下の有限値が必要です");
        }
    }
    for (const StructuralEdge& edge : graph.edges) {
        if (edge.support >= graph.nodes.size() || edge.dependent >= graph.nodes.size()) {
            throw std::invalid_argument("辺の添字がノードの範囲外です");
        }
        if (edge.support == edge.dependent) {
            throw std::invalid_argument("自己辺は許可しません");
        }
        if (!IsNonNegativeFinite(edge.coupling)) {
            throw std::invalid_argument("coupling は 0 以上の有限値が必要です");
        }
    }
}

SeismicResult PropagateShock(const StructuralGraph& graph, std::size_t source, double local_damage,
                             std::size_t max_depth) {
    ValidateGraph(graph);
    if (source >= graph.nodes.size()) {
        throw std::invalid_argument("震源の添字がノードの範囲外です");
    }
    if (!IsNonNegativeFinite(local_damage)) {
        throw std::invalid_argument("局所ダメージは 0 以上の有限値が必要です");
    }
    if (max_depth > kMaxPropagationDepth) {
        throw std::invalid_argument("段数が上限 kMaxPropagationDepth を超えています");
    }
    return PropagateWithOutgoing(graph, BuildOutgoing(graph), source, local_damage, max_depth);
}

std::vector<SquareSeismic> BuildSeismicMap(const StructuralGraph& graph, const std::vector<SquareProbeSample>& samples,
                                           std::size_t max_depth) {
    ValidateGraph(graph);
    if (max_depth > kMaxPropagationDepth) {
        throw std::invalid_argument("段数が上限 kMaxPropagationDepth を超えています");
    }
    if (samples.empty() || samples.size() > kMaxImportantSquares) {
        throw std::invalid_argument("重要地点の個数が範囲外です");
    }

    const std::vector<std::vector<Outgoing>> outgoing = BuildOutgoing(graph);
    std::vector<bool> seen(graph.nodes.size(), false);
    std::vector<SquareSeismic> map;
    map.reserve(samples.size());

    for (const SquareProbeSample& sample : samples) {
        if (sample.node >= graph.nodes.size()) {
            throw std::invalid_argument("地点の添字がノードの範囲外です");
        }
        if (seen[sample.node]) {
            throw std::invalid_argument("同じ地点が重複しています");
        }
        seen[sample.node] = true;
        ValidateSample(sample);

        /* 各 probe の CollapseMagnitude（局所 + 伝播）を集計する */
        double total_sum = 0.0;
        double local_sum = 0.0;
        SquareSeismic square;
        square.node = sample.node;
        for (const ProbeSample& probe : sample.probes) {
            const SeismicResult result =
                PropagateWithOutgoing(graph, outgoing, sample.node, probe.local_damage, max_depth);
            total_sum += result.local_damage + result.propagated_damage;
            local_sum += result.local_damage;
            square.propagation_depth = std::max(square.propagation_depth, result.propagation_depth);
            square.propagation_breadth = std::max(square.propagation_breadth, result.propagation_breadth);
        }
        const auto probe_count = static_cast<double>(sample.probes.size());
        square.intensity = total_sum / probe_count;
        square.amplification = local_sum > 0.0 ? total_sum / local_sum : 0.0;
        square.stability_reserve = 1.0 / (1.0 + square.intensity);
        map.push_back(square);
    }

    std::sort(map.begin(), map.end(), [](const SquareSeismic& a, const SquareSeismic& b) { return a.node < b.node; });
    return map;
}

std::optional<std::size_t> FindEpicenter(const std::vector<SquareSeismic>& map) {
    if (map.empty()) {
        return std::nullopt;
    }
    const SquareSeismic* best = &map.front();
    for (const SquareSeismic& square : map) {
        /* 同点は添字の小さい地点を優先する */
        if (square.intensity > best->intensity || (square.intensity == best->intensity && square.node < best->node)) {
            best = &square;
        }
    }
    return best->node;
}

std::vector<FaultLine> ExtractFaultLines(const StructuralGraph& graph, const std::vector<SquareSeismic>& map,
                                         double threshold, std::size_t max_depth) {
    ValidateGraph(graph);
    if (!IsNonNegativeFinite(threshold)) {
        throw std::invalid_argument("threshold は 0 以上の有限値が必要です");
    }
    if (max_depth > kMaxPropagationDepth) {
        throw std::invalid_argument("段数が上限 kMaxPropagationDepth を超えています");
    }

    std::vector<bool> hot(graph.nodes.size(), false);
    for (const SquareSeismic& square : map) {
        if (square.node >= graph.nodes.size()) {
            throw std::invalid_argument("地点の添字がノードの範囲外です");
        }
        if (square.intensity >= threshold) {
            hot[square.node] = true;
        }
    }

    /* 高脆弱な支えを持つ地点は、支えの側から辿られるので始点にしない（部分経路の重複を防ぐ） */
    std::vector<bool> has_hot_support(graph.nodes.size(), false);
    for (const StructuralEdge& edge : graph.edges) {
        if (hot[edge.support]) {
            has_hot_support[edge.dependent] = true;
        }
    }

    const std::vector<std::vector<Outgoing>> outgoing = BuildOutgoing(graph);
    std::vector<FaultLine> lines;
    /* 段数上限は「ノード数 = 段数 + 1」で表す */
    const std::size_t max_nodes = max_depth + 1;
    for (std::size_t start = 0; start < graph.nodes.size(); ++start) {
        if (!hot[start] || has_hot_support[start]) {
            continue;
        }
        std::vector<std::size_t> path{start};
        std::vector<bool> on_path(graph.nodes.size(), false);
        on_path[start] = true;
        ExtendFaultPath(outgoing, hot, max_nodes, path, on_path, lines);
    }
    return lines;
}

SeismicScore ComputeSeismicScore(const SeismicScoreInput& input, const SeismicScoreWeights& weights,
                                 double base_floor) {
    const double values[] = {
        input.attack_gain, input.reinforcement_gain, input.base_value, weights.alpha, weights.beta, weights.gamma,
        base_floor};
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("SeismicScore の入力と重みは有限値が必要です");
        }
    }
    SeismicScore result;
    result.score =
        weights.alpha * input.attack_gain + weights.beta * input.reinforcement_gain + weights.gamma * input.base_value;
    result.passes_floor = input.base_value >= base_floor;
    return result;
}

std::vector<std::size_t> SelectRootCandidates(const std::vector<SeismicScore>& scores, std::size_t top_n) {
    if (top_n == 0 || top_n > kMaxRootTopN) {
        throw std::invalid_argument("top_n は 1 以上 kMaxRootTopN 以下が必要です");
    }
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (scores[i].passes_floor) {
            indices.push_back(i);
        }
    }
    /* 安定ソートにより、同点は入力の添字が小さい方が先になる */
    std::stable_sort(indices.begin(), indices.end(),
                     [&scores](std::size_t a, std::size_t b) { return scores[a].score > scores[b].score; });
    if (indices.size() > top_n) {
        indices.resize(top_n);
    }
    return indices;
}

} // namespace kadoka::pure_seismic
