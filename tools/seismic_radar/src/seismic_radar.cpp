#include "kadoka/seismic_radar/seismic_radar.hpp"

/* {
  "責務": "[SeismicRadar の実装（#390）: 構造グラフへの仮想摂動、有界な伝播、SeismicMap・FaultLine・候補手の震度評価]",
  "依存": "[標準ライブラリのみ]"
} */

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <string>

namespace kadoka::seismic_radar {
namespace {

// 固定 ProbeSet（#390 v0 の順序。probes_per_square はこの先頭から取る）
constexpr std::array<ProbeKind, kFixedProbeSetSize> kFixedProbes = {
    ProbeKind::ControlPressurePlus, ProbeKind::ControlPressureMinus, ProbeKind::DefenderRemoval,
    ProbeKind::AttackerAddition,    ProbeKind::LineOpenClose,        ProbeKind::KeySquareOccupation,
    ProbeKind::MobilityReduction,
};

// probe の損失の大きさ（仮の値、#390）。添字は ProbeKind の順
constexpr std::array<double, kFixedProbeSetSize> kProbeMagnitudes = {
    0.20, 0.30, 0.35, 0.25, 0.30, 0.40, 0.20,
};

/* {
  "責務": "[invalid: 不正な入力を表す std::invalid_argument を作る（接頭辞つき）]",
  "引数": "[message: 原因の説明]",
  "戻り値": "[error: 例外オブジェクト]",
  "副作用": "[なし]"
} */
std::invalid_argument invalid(const std::string& message) {
    return std::invalid_argument("seismic_radar: " + message);
}

} // namespace

// validate_graph の実装。節と辺の整合を順に確かめる。
void validate_graph(const StructuralGraph& graph) {
    const std::size_t count = graph.nodes.size();
    for (std::size_t i = 0; i < count; ++i) {
        const StructuralNode& node = graph.nodes[i];
        if (node.id != i) {
            throw invalid("node id must equal its index");
        }
        if (node.square >= kSquareCount) {
            throw invalid("square out of range");
        }
        if (!std::isfinite(node.stability) || node.stability < 0.0 || node.stability > 1.0) {
            throw invalid("stability must be in [0,1]");
        }
    }
    for (const StructuralEdge& edge : graph.edges) {
        if (edge.support >= count || edge.dependent >= count) {
            throw invalid("edge refers to a missing node");
        }
        if (edge.support == edge.dependent) {
            throw invalid("self loop is not allowed");
        }
        if (!std::isfinite(edge.coupling) || edge.coupling < 0.0 || edge.coupling > 1.0) {
            throw invalid("coupling must be in [0,1]");
        }
    }
}

// validate_params の実装。個数は #390 の上限、重みと閾値は有限な値を求める。
void validate_params(const SeismicParams& params) {
    if (params.important_squares < 1 || params.important_squares > kMaxImportantSquares) {
        throw invalid("important_squares out of range");
    }
    if (params.probes_per_square < 1 || params.probes_per_square > static_cast<int>(kFixedProbeSetSize)) {
        throw invalid("probes_per_square out of range");
    }
    if (params.propagation_depth < 1 || params.propagation_depth > kMaxPropagationDepth) {
        throw invalid("propagation_depth out of range");
    }
    if (params.root_top_n < 1 || params.root_top_n > kMaxRootTopN) {
        throw invalid("root_top_n out of range");
    }
    if (params.max_fault_lines < 0 || params.fault_expansion_budget < 0) {
        throw invalid("fault limits must not be negative");
    }
    const double values[] = {
        params.collapse_threshold,
        params.fault_coupling_threshold,
        params.fault_intensity_threshold,
        params.reinforcement_delta,
        params.alpha,
        params.beta,
        params.gamma,
        params.base_strength_floor,
    };
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw invalid("parameter must be finite");
        }
    }
    if (params.collapse_threshold < 0.0 || params.fault_coupling_threshold < 0.0 ||
        params.fault_coupling_threshold > 1.0 || params.reinforcement_delta < 0.0 || params.reinforcement_delta > 1.0 ||
        params.alpha < 0.0 || params.beta < 0.0 || params.gamma < 0.0) {
        throw invalid("parameter out of range");
    }
}

// fixed_probe_set の実装。静的な配列を返す。
std::span<const ProbeKind> fixed_probe_set() {
    return kFixedProbes;
}

// probe_magnitude の実装。種類の添字で固定値を引く。
double probe_magnitude(ProbeKind kind) {
    return kProbeMagnitudes[static_cast<std::size_t>(kind)];
}

// probe_node の実装。損失は根から始め、ラウンドごとに伝達の強さで隣へ渡す。
// 各節の損失は安定度を超えない。ラウンド数は propagation_depth で止まるので、循環があっても有限。
SeismicResult probe_node(const StructuralGraph& graph,
                         const std::vector<std::vector<std::pair<std::uint32_t, double>>>& adjacency,
                         std::span<const double> stability, std::uint32_t root, ProbeKind kind,
                         const SeismicParams& params, SeismicTelemetry& telemetry) {
    const std::size_t count = graph.nodes.size();
    if (root >= count) {
        throw invalid("root out of range");
    }
    if (stability.size() != count || adjacency.size() != count) {
        throw invalid("stability or adjacency size mismatch");
    }

    std::vector<double> loss(count, 0.0);
    std::vector<double> pending(count, 0.0);
    const double local = std::min(stability[root], probe_magnitude(kind));
    loss[root] = local;
    pending[root] = local;
    ++telemetry.probes_evaluated;

    int depth = 0;
    for (int round = 1; round <= params.propagation_depth; ++round) {
        std::vector<double> next(count, 0.0);
        bool transmitted = false;
        for (std::size_t u = 0; u < count; ++u) {
            if (pending[u] <= 0.0) {
                continue;
            }
            for (const auto& [dependent, coupling] : adjacency[u]) {
                const double room = stability[dependent] - loss[dependent];
                const double add = std::min(room, coupling * pending[u]);
                if (add <= 0.0) {
                    continue;
                }
                loss[dependent] += add;
                next[dependent] += add;
                transmitted = true;
                ++telemetry.nodes_visited;
            }
        }
        if (!transmitted) {
            break;
        }
        depth = round;
        pending = std::move(next);
    }
    telemetry.max_propagation_depth = std::max(telemetry.max_propagation_depth, depth);

    SeismicResult result;
    result.local_damage = local;
    for (std::size_t v = 0; v < count; ++v) {
        if (v != root) {
            result.propagated_damage += loss[v];
        }
        if (stability[v] - loss[v] < params.collapse_threshold) {
            ++result.collapsed_count;
        }
    }
    result.amplification = local > 0.0 ? result.propagated_damage / local : 0.0;
    result.propagation_depth = depth;
    return result;
}

// node_intensity の実装。固定 ProbeSet の先頭 probes_per_square 件について CollapseMagnitude の平均を取る。
double node_intensity(TurnContext& context, std::span<const double> stability, std::uint32_t root,
                      double& amplification) {
    double total = 0.0;
    double amp_total = 0.0;
    const int count = context.params.probes_per_square;
    for (int i = 0; i < count; ++i) {
        const SeismicResult result =
            probe_node(context.graph, context.adjacency, stability, root, kFixedProbes[static_cast<std::size_t>(i)],
                       context.params, context.telemetry);
        total += result.local_damage + result.propagated_damage;
        amp_total += result.amplification;
    }
    amplification = amp_total / count;
    return total / count;
}

// build_turn_context の実装。安定度の低い節から重要地点を選び、震度と断層を求める。
TurnContext build_turn_context(const StructuralGraph& graph, const SeismicParams& params) {
    validate_graph(graph);
    validate_params(params);

    TurnContext context;
    context.graph = graph;
    context.params = params;
    const std::size_t count = graph.nodes.size();
    context.stability.resize(count);
    context.adjacency.assign(count, {});
    for (std::size_t i = 0; i < count; ++i) {
        context.stability[i] = graph.nodes[i].stability;
    }
    for (const StructuralEdge& edge : graph.edges) {
        context.adjacency[edge.support].emplace_back(edge.dependent, edge.coupling);
    }

    // 重要地点: 安定度の昇順、同点は添字の昇順
    std::vector<std::uint32_t> order(count);
    std::iota(order.begin(), order.end(), 0U);
    std::stable_sort(order.begin(), order.end(),
                     [&](std::uint32_t a, std::uint32_t b) { return context.stability[a] < context.stability[b]; });
    const std::size_t take = std::min(order.size(), static_cast<std::size_t>(params.important_squares));
    for (std::size_t k = 0; k < take; ++k) {
        const std::uint32_t node = order[k];
        double amplification = 0.0;
        const double intensity = node_intensity(context, context.stability, node, amplification);
        SeismicMapEntry entry;
        entry.node = node;
        entry.square = graph.nodes[node].square;
        entry.intensity = intensity;
        entry.stability_reserve = 1.0 / (1.0 + intensity);
        entry.amplification = amplification;
        context.map.push_back(entry);
    }

    // 断層: 震度の高い震源から、伝達の強い辺だけを深さの上限までたどる（有界）
    std::vector<std::uint32_t> path;
    const std::size_t max_nodes = static_cast<std::size_t>(params.propagation_depth) + 1;
    const auto expand = [&](auto&& self, std::uint32_t node, double epicenter_intensity) -> void {
        if (context.telemetry.budget_exhausted) {
            return;
        }
        if (context.telemetry.fault_expansions >= static_cast<std::uint64_t>(params.fault_expansion_budget)) {
            context.telemetry.budget_exhausted = true;
            return;
        }
        ++context.telemetry.fault_expansions;
        path.push_back(node);
        if (path.size() >= 2) {
            context.fault_lines.push_back(FaultLine{path, epicenter_intensity});
        }
        if (path.size() < max_nodes) {
            for (const auto& [dependent, coupling] : context.adjacency[node]) {
                if (coupling < params.fault_coupling_threshold ||
                    std::find(path.begin(), path.end(), dependent) != path.end()) {
                    continue;
                }
                self(self, dependent, epicenter_intensity);
            }
        }
        path.pop_back();
    };
    for (const SeismicMapEntry& entry : context.map) {
        if (entry.intensity >= params.fault_intensity_threshold) {
            expand(expand, entry.node, entry.intensity);
        }
    }
    // 並べ替え: 震源の震度の降順、長さの降順、節の並びの昇順（決定的）
    std::stable_sort(context.fault_lines.begin(), context.fault_lines.end(),
                     [](const FaultLine& a, const FaultLine& b) {
                         if (a.epicenter_intensity != b.epicenter_intensity) {
                             return a.epicenter_intensity > b.epicenter_intensity;
                         }
                         if (a.node_ids.size() != b.node_ids.size()) {
                             return a.node_ids.size() > b.node_ids.size();
                         }
                         return a.node_ids < b.node_ids;
                     });
    if (context.fault_lines.size() > static_cast<std::size_t>(params.max_fault_lines)) {
        context.fault_lines.resize(static_cast<std::size_t>(params.max_fault_lines));
    }
    return context;
}

// evaluate_candidate の実装。補強は安定度の増分として重要地点の震度に反映し、その低下を測る。
CandidateScore evaluate_candidate(TurnContext& context, const CandidateSignal& candidate) {
    const std::size_t count = context.graph.nodes.size();
    for (const std::uint32_t node : candidate.stimulated_nodes) {
        if (node >= count) {
            throw invalid("stimulated node out of range");
        }
    }
    for (const std::uint32_t node : candidate.reinforced_nodes) {
        if (node >= count) {
            throw invalid("reinforced node out of range");
        }
    }

    CandidateScore score;
    // AttackSeismicGain: 刺激した重要地点の震度の最大（重要地点外は0）
    for (const SeismicMapEntry& entry : context.map) {
        if (std::find(candidate.stimulated_nodes.begin(), candidate.stimulated_nodes.end(), entry.node) !=
            candidate.stimulated_nodes.end()) {
            score.attack_gain = std::max(score.attack_gain, entry.intensity);
        }
    }

    // ReinforcementGain: 補強後の安定度で重要地点の震度を再計算し、低下の合計
    if (!candidate.reinforced_nodes.empty()) {
        std::vector<double> stability = context.stability;
        for (const std::uint32_t node : candidate.reinforced_nodes) {
            stability[node] = std::min(1.0, stability[node] + context.params.reinforcement_delta);
        }
        for (const SeismicMapEntry& entry : context.map) {
            double amplification = 0.0;
            const double after = node_intensity(context, stability, entry.node, amplification);
            score.reinforcement_gain += std::max(0.0, entry.intensity - after);
        }
    }

    const SeismicParams& params = context.params;
    score.score =
        params.alpha * score.attack_gain + params.beta * score.reinforcement_gain + params.gamma * candidate.base_value;
    score.eligible = candidate.base_value >= params.base_strength_floor;
    return score;
}

// choose_seismic_candidate の実装。入力順の先頭 root_top_n 件を評価し、下限を満たす最大を選ぶ。
std::optional<std::size_t> choose_seismic_candidate(TurnContext& context, std::span<const CandidateSignal> candidates) {
    const std::size_t limit = std::min(candidates.size(), static_cast<std::size_t>(context.params.root_top_n));
    std::optional<std::size_t> best;
    double best_score = 0.0;
    for (std::size_t i = 0; i < limit; ++i) {
        const CandidateScore score = evaluate_candidate(context, candidates[i]);
        if (!score.eligible) {
            continue;
        }
        if (!best || score.score > best_score) {
            best = i;
            best_score = score.score;
        }
    }
    return best;
}

} // namespace kadoka::seismic_radar
