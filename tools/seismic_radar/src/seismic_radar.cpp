#include "kadoka/seismic/seismic_radar.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::seismic {
namespace {

// 伝播の深さの上限として許す最大値（aftershock は 2〜3 まで。#390）
constexpr int kMaxAllowedDepth = 3;
// 盤面の升の数（0〜80）
constexpr std::size_t kSquareCount = 81;
// 親が無いことを表す番号
constexpr std::size_t kNoParent = std::numeric_limits<std::size_t>::max();

// {
//   責務: [Adjacency: 支えのノード番号ごとの依存先（依存先の番号と伝わりやすさ）の列],
//   補足: [入力の辺の順序を保つ]
// }
using Adjacency = std::vector<std::vector<std::pair<std::size_t, double>>>;

// {
//   責務: [GraphIndex: 検証済みグラフをノード番号ベースで扱うための索引],
//   フィールド: [index_of: ノード id から入力位置への対応] [adjacency: 依存辺の隣接リスト] [stability: 入力位置ごとの元の安定度]
// }
struct GraphIndex {
    std::map<NodeId, std::size_t> index_of{};
    Adjacency adjacency{};
    std::vector<double> stability{};
};

// {
//   責務: [Propagation: 1地点・1 probe の伝播の内部結果（入力位置で表す）],
//   フィールド: [local: 局所損傷] [propagated: 伝播損傷の総和] [amplification: 増幅率] [depth: 到達した最大の深さ]
//              [visited: 訪問したノード数] [limit: 深さの上限で止まったか] [path: 最も深い経路の入力位置列]
// }
struct Propagation {
    double local = 0.0;
    double propagated = 0.0;
    double amplification = 0.0;
    int depth = 0;
    std::size_t visited = 0;
    bool limit = false;
    std::vector<std::size_t> path{};
};

// {
//   責務: [MapBuild: 重要地点の集計結果（震度マップ・断層線・テレメトリ）],
//   フィールド: [map: 地点ごとの震度] [faults: 断層線] [telemetry: 観測値]
// }
struct MapBuild {
    std::vector<SeismicMapEntry> map{};
    std::vector<FaultLine> faults{};
    SeismicTelemetry telemetry{};
};

// {
//   責務: [clamp_unit: 値を [0, 1] に丸める],
//   処理: [1: std::clamp で範囲に収める],
//   引数: [value: 丸める値],
//   戻り値: [clamped: [0, 1] の値],
//   副作用: [なし],
//   エラー: [なし]
// }
double clamp_unit(const double value) {
    return std::clamp(value, 0.0, 1.0);
}

// {
//   責務: [validate_probe: probe の強さが (0, 1] の有限値かを確かめる],
//   処理: [1: 有限かつ 0 より大きく 1 以下かを確かめる],
//   引数: [probe: 検査する probe],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外は std::invalid_argument]
// }
void validate_probe(const Probe& probe) {
    if (!std::isfinite(probe.strength) || probe.strength <= 0.0 || probe.strength > 1.0)
        throw std::invalid_argument("probe の強さは (0, 1] の有限値である必要があります");
}

// {
//   責務: [validate_config: 震度計算の設定が仕様の範囲内かを確かめる],
//   処理: [1: 地点数と probe 数の範囲を確かめる] [2: 伝播の深さの範囲を確かめる] [3: 閾値と重みが有限で非負かを確かめる] [4: 強さの床が有限かを確かめる],
//   引数: [config: 検査する設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外は std::invalid_argument]
// }
void validate_config(const SeismicConfig& config) {
    if (config.probes_per_square < 1 || config.probes_per_square > fixed_probe_set().size())
        throw std::invalid_argument("probes_per_square は 1 以上、固定 probe 数以下である必要があります");
    if (config.propagation_depth < 1 || config.propagation_depth > kMaxAllowedDepth)
        throw std::invalid_argument("propagation_depth は 1 以上 3 以下である必要があります");
    const double non_negative[] = {config.min_damage, config.fault_threshold, config.alpha, config.beta, config.gamma};
    for (const double value : non_negative) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("閾値と重みは有限な非負値である必要があります");
    }
    if (!std::isfinite(config.strength_floor))
        throw std::invalid_argument("strength_floor は有限値である必要があります");
}

// {
//   責務: [build_index: 検証済みグラフからノード番号の索引と隣接リストを作る],
//   処理: [1: id と入力位置の対応を作る] [2: 辺を支えから依存先へ隣接リストに入れる] [3: 元の安定度を並べる],
//   引数: [graph: 検証済みのグラフ],
//   戻り値: [index: 作った索引],
//   副作用: [なし],
//   エラー: [なし（検証は呼び出し側で済ませる）]
// }
GraphIndex build_index(const StructuralGraph& graph) {
    GraphIndex index;
    index.stability.reserve(graph.nodes.size());
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        index.index_of.emplace(graph.nodes[i].id, i);
        index.stability.push_back(graph.nodes[i].stability);
    }
    index.adjacency.assign(graph.nodes.size(), {});
    for (const StructuralEdge& edge : graph.edges) {
        const std::size_t support = index.index_of.at(edge.support);
        const std::size_t dependent = index.index_of.at(edge.dependent);
        index.adjacency[support].emplace_back(dependent, edge.coupling);
    }
    return index;
}

// {
//   責務: [propagate: 1地点に1つの probe を加え、深さの上限まで依存辺を伝播させる],
//   処理: [1: 局所損傷 = 強さ * (1 - 安定度) を求める] [2: 深さごとに依存先へ incoming = 運ばれた損傷 * 伝わりやすさ * (1 - 依存先の安定度) を伝える]
//         [3: 訪問済みと打ち切りの下限で止める] [4: 深さの上限で止め、次の層が残れば limit を立てる] [5: 最も深く届いた経路を求める],
//   引数: [adjacency: 依存辺の隣接リスト] [stability: 適用後の安定度] [origin: 起点の入力位置] [probe: 加える probe] [config: 上限の設定],
//   戻り値: [result: 伝播の内部結果],
//   副作用: [なし],
//   エラー: [なし（入力は呼び出し側で検証済み）],
//   補足: [各ノードは1回の probe で最大1回だけ訪問する。循環があっても止まる]
// }
Propagation propagate(const Adjacency& adjacency, const std::vector<double>& stability, const std::size_t origin,
                      const Probe& probe, const SeismicConfig& config) {
    Propagation result;
    const std::size_t count = stability.size();
    result.local = probe.strength * (1.0 - stability[origin]);

    std::vector<bool> visited(count, false);
    std::vector<double> carried(count, 0.0);
    std::vector<std::size_t> parent(count, kNoParent);
    std::vector<int> depth_of(count, 0);
    visited[origin] = true;
    carried[origin] = result.local;
    result.visited = 1;

    std::vector<std::size_t> frontier{origin};
    for (int depth = 1; depth <= config.propagation_depth && !frontier.empty(); ++depth) {
        std::vector<std::size_t> next;
        for (const std::size_t from : frontier) {
            for (const auto& [to, coupling] : adjacency[from]) {
                if (visited[to])
                    continue;
                const double incoming = carried[from] * coupling * (1.0 - stability[to]);
                // 下限未満の損傷は伝えない（伝播を有限にする打ち切り）
                if (incoming <= 0.0 || incoming < config.min_damage)
                    continue;
                visited[to] = true;
                carried[to] = incoming;
                parent[to] = from;
                depth_of[to] = depth;
                result.propagated += incoming;
                result.depth = std::max(result.depth, depth);
                ++result.visited;
                next.push_back(to);
            }
        }
        // 上限の層で次の層が残れば、上限で止まったことを記録する
        if (depth == config.propagation_depth)
            result.limit = !next.empty();
        frontier = std::move(next);
    }

    result.amplification = result.local > 0.0 ? result.propagated / result.local : 0.0;

    // 最も深く届いたノード（同深さなら損傷が大きく、入力位置が小さいもの）を終点にする
    std::size_t best = origin;
    for (std::size_t i = 0; i < count; ++i) {
        if (!visited[i] || i == origin)
            continue;
        const bool deeper = depth_of[i] > depth_of[best];
        const bool same_depth_stronger = depth_of[i] == depth_of[best] && carried[i] > carried[best];
        if (deeper || same_depth_stronger)
            best = i;
    }
    // 終点から起点へ親をたどり、起点から終点の順に並べる
    for (std::size_t at = best; at != kNoParent; at = parent[at])
        result.path.push_back(at);
    std::reverse(result.path.begin(), result.path.end());
    return result;
}

// {
//   責務: [select_origins: 重要地点の入力位置を重要度の降順（同点は id の昇順）で選ぶ],
//   処理: [1: 入力位置の列を作る] [2: 重要度の降順、同点は id の昇順に並べる] [3: 重要地点の上限まで切り詰める],
//   引数: [graph: 検証済みのグラフ] [config: 上限の設定],
//   戻り値: [origins: 重要地点の入力位置の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::size_t> select_origins(const StructuralGraph& graph, const SeismicConfig& config) {
    std::vector<std::size_t> order(graph.nodes.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&graph](const std::size_t lhs, const std::size_t rhs) {
        const StructuralNode& a = graph.nodes[lhs];
        const StructuralNode& b = graph.nodes[rhs];
        if (a.importance != b.importance)
            return a.importance > b.importance;
        return a.id < b.id;
    });
    if (order.size() > config.important_squares)
        order.resize(config.important_squares);
    return order;
}

// {
//   責務: [active_probes: 地点ごとに使う固定 probe の列を返す],
//   処理: [1: 固定 probe 集合を取る] [2: probes_per_square 件に切り詰める],
//   引数: [config: 上限の設定],
//   戻り値: [probes: 使う probe の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<Probe> active_probes(const SeismicConfig& config) {
    std::vector<Probe> probes = fixed_probe_set();
    probes.resize(std::min(config.probes_per_square, probes.size()));
    return probes;
}

// {
//   責務: [build_map: 指定の地点へ固定 probe を加え、震度マップと（指定時）断層線を集計する],
//   処理: [1: 地点ごとに probe の伝播を求める] [2: 震度と増幅率と深さを平均・最大で集計する] [3: 断層線の候補を経路ごとにまとめる（指定時）] [4: テレメトリを数える],
//   引数: [graph: 検証済みのグラフ] [index: 索引] [stability: 適用後の安定度] [origins: 地点の入力位置] [probes: 使う probe]
//        [config: 上限の設定] [want_faults: 断層線を作るか],
//   戻り値: [built: 震度マップ・断層線・テレメトリ],
//   副作用: [なし],
//   エラー: [なし]
//   補足: [震度 = probe 平均の（局所損傷 + 伝播損傷）。断層線は強さの降順、同点は経路の辞書順]
// }
MapBuild build_map(const StructuralGraph& graph, const GraphIndex& index, const std::vector<double>& stability,
                   const std::vector<std::size_t>& origins, const std::vector<Probe>& probes,
                   const SeismicConfig& config, const bool want_faults) {
    MapBuild built;
    std::map<std::vector<NodeId>, double> fault_strength;
    const double probe_count = static_cast<double>(probes.size());

    for (const std::size_t origin : origins) {
        double intensity_sum = 0.0;
        double amplification_sum = 0.0;
        int depth_max = 0;
        for (const Probe& probe : probes) {
            const Propagation prop = propagate(index.adjacency, stability, origin, probe, config);
            intensity_sum += prop.local + prop.propagated;
            amplification_sum += prop.amplification;
            depth_max = std::max(depth_max, prop.depth);

            built.telemetry.probes_applied += 1;
            built.telemetry.nodes_visited += prop.visited;
            built.telemetry.max_propagation_depth = std::max(built.telemetry.max_propagation_depth, prop.depth);
            built.telemetry.depth_limit_reached = built.telemetry.depth_limit_reached || prop.limit;

            // 2ノード以上の経路で、総伝播量が閾値以上なら断層線の候補にする
            if (want_faults && prop.path.size() >= 2 && prop.propagated >= config.fault_threshold) {
                std::vector<NodeId> ids;
                ids.reserve(prop.path.size());
                for (const std::size_t at : prop.path)
                    ids.push_back(graph.nodes[at].id);
                auto [slot, inserted] = fault_strength.emplace(ids, prop.propagated);
                if (!inserted)
                    slot->second = std::max(slot->second, prop.propagated);
            }
        }

        SeismicMapEntry entry;
        entry.node = graph.nodes[origin].id;
        entry.intensity = intensity_sum / probe_count;
        entry.amplification = amplification_sum / probe_count;
        entry.propagation_depth = depth_max;
        entry.stability_reserve = clamp_unit(1.0 - entry.intensity);
        built.map.push_back(entry);
    }

    for (auto& [path, strength] : fault_strength)
        built.faults.push_back(FaultLine{path, strength});
    // 同点は辞書順のまま残す（stable_sort）
    std::stable_sort(built.faults.begin(), built.faults.end(),
                     [](const FaultLine& lhs, const FaultLine& rhs) { return lhs.strength > rhs.strength; });
    return built;
}

// {
//   責務: [find_node_index: ノード id から入力位置を求める（未知の id は拒否する）],
//   処理: [1: 索引から探す] [2: 無ければ例外を送出する],
//   引数: [index: 索引] [id: 探すノード id],
//   戻り値: [position: 入力位置],
//   副作用: [なし],
//   エラー: [未知の id は std::invalid_argument]
// }
std::size_t find_node_index(const GraphIndex& index, const NodeId id) {
    const auto found = index.index_of.find(id);
    if (found == index.index_of.end())
        throw std::invalid_argument("未知のノード id が指定されました");
    return found->second;
}

// {
//   責務: [validate_candidate: 候補手の基本価値と安定度の変化が仕様の範囲内かを確かめる],
//   処理: [1: 基本価値が有限かを確かめる] [2: 各変化のノード id と変化量を確かめる],
//   引数: [candidate: 検査する候補] [index: 索引],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [非有限の基本価値・未知の id・変化量が [-1, 1] の外は std::invalid_argument]
// }
void validate_candidate(const CandidateEffect& candidate, const GraphIndex& index) {
    if (!std::isfinite(candidate.base_value))
        throw std::invalid_argument("候補の基本価値は有限値である必要があります");
    for (const StabilityChange& change : candidate.changes) {
        find_node_index(index, change.node);
        if (!std::isfinite(change.delta) || change.delta < -1.0 || change.delta > 1.0)
            throw std::invalid_argument("安定度の変化量は [-1, 1] の有限値である必要があります");
    }
}

} // namespace

// {
//   責務: [validate_graph: グラフと設定が仕様の範囲内かを確かめる],
//   処理: [1: 各ノードの安定度・重要度・升の番号を確かめる] [2: id の一意性を確かめる] [3: 各辺の伝わりやすさ・端点・自己ループを確かめる] [4: 設定を確かめる],
//   引数: [graph: 検査するグラフ] [config: 検査する設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外・未知の id・重複 id・自己ループは std::invalid_argument]
// }
void validate_graph(const StructuralGraph& graph, const SeismicConfig& config) {
    validate_config(config);
    std::map<NodeId, bool> seen;
    for (const StructuralNode& node : graph.nodes) {
        if (seen.count(node.id) != 0)
            throw std::invalid_argument("ノード id が重複しています");
        seen.emplace(node.id, true);
        if (!std::isfinite(node.stability) || node.stability < 0.0 || node.stability > 1.0)
            throw std::invalid_argument("安定度は [0, 1] の有限値である必要があります");
        if (!std::isfinite(node.importance) || node.importance < 0.0 || node.importance > 1.0)
            throw std::invalid_argument("重要度は [0, 1] の有限値である必要があります");
        if (node.square >= kSquareCount)
            throw std::invalid_argument("升の番号は 0 以上 80 以下である必要があります");
    }
    for (const StructuralEdge& edge : graph.edges) {
        if (seen.count(edge.support) == 0 || seen.count(edge.dependent) == 0)
            throw std::invalid_argument("辺の端点に未知のノード id が指定されました");
        if (edge.support == edge.dependent)
            throw std::invalid_argument("自己ループの辺は指定できません");
        if (!std::isfinite(edge.coupling) || edge.coupling < 0.0 || edge.coupling > 1.0)
            throw std::invalid_argument("伝わりやすさは [0, 1] の有限値である必要があります");
    }
}

// {
//   責務: [fixed_probe_set: 固定の probe 集合を返す（決定的で、局面に依存しない）],
//   処理: [1: 4種の probe を既定の強さで固定の順に並べる],
//   引数: [なし],
//   戻り値: [probes: probe の列（順序は固定）],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [強さは #390 の仮の値]
// }
std::vector<Probe> fixed_probe_set() {
    return {
        Probe{ProbeKind::ControlPressure, 0.5},    // #390 仮
        Probe{ProbeKind::DefenderRemoval, 1.0},    // #390 仮
        Probe{ProbeKind::LineOpen, 0.75},          // #390 仮
        Probe{ProbeKind::MobilityReduction, 0.25}, // #390 仮
    };
}

// {
//   責務: [probe_node: 1地点に1つの probe を加え、有界な伝播の結果を返す],
//   処理: [1: 入力とともに起点と probe を検証する] [2: 索引を作る] [3: 伝播を求める] [4: 経路を id に戻す],
//   引数: [graph: 検証するグラフ] [origin: 起点のノード id] [probe: 加える probe] [config: 上限の設定],
//   戻り値: [result: 伝播の結果],
//   副作用: [なし],
//   エラー: [起点が無い・probe や設定が範囲外なら std::invalid_argument],
//   補足: [各ノードは1回の probe で最大1回だけ訪問する。循環があっても止まる]
// }
SeismicResult probe_node(const StructuralGraph& graph, const NodeId origin, const Probe& probe,
                         const SeismicConfig& config) {
    validate_graph(graph, config);
    validate_probe(probe);
    const GraphIndex index = build_index(graph);
    const std::size_t start = find_node_index(index, origin);

    const Propagation prop = propagate(index.adjacency, index.stability, start, probe, config);
    SeismicResult result;
    result.local_damage = prop.local;
    result.propagated_damage = prop.propagated;
    result.amplification = prop.amplification;
    result.propagation_depth = prop.depth;
    result.visited_nodes = prop.visited;
    result.depth_limit_reached = prop.limit;
    result.path.reserve(prop.path.size());
    for (const std::size_t at : prop.path)
        result.path.push_back(graph.nodes[at].id);
    return result;
}

// {
//   責務: [analyze: 重要地点へ固定 probe を加え、震度マップと断層線を1回だけ作る],
//   処理: [1: 入力と設定を検証する] [2: 索引・重要地点・probe を作る] [3: 震度マップと断層線を集計する],
//   引数: [graph: 検証するグラフ] [config: 震度計算の設定],
//   戻り値: [analysis: 震度マップ・断層線・テレメトリ],
//   副作用: [なし],
//   エラー: [入力の検証に失敗すると std::invalid_argument],
//   補足: [同じ入力と設定なら同じ結果を返す。学習は行わない]
// }
SeismicAnalysis analyze(const StructuralGraph& graph, const SeismicConfig& config) {
    validate_graph(graph, config);
    const GraphIndex index = build_index(graph);
    const std::vector<std::size_t> origins = select_origins(graph, config);
    const std::vector<Probe> probes = active_probes(config);
    MapBuild built = build_map(graph, index, index.stability, origins, probes, config, true);

    SeismicAnalysis analysis;
    analysis.map = std::move(built.map);
    analysis.fault_lines = std::move(built.faults);
    analysis.telemetry = built.telemetry;
    return analysis;
}

// {
//   責務: [select_seismic_candidate: 候補手を震度で評価し、強さの床を満たす SeismicScore 最大の候補を選ぶ],
//   処理: [1: 入力と候補を検証する] [2: 基本価値の高い順に上位 root_top_n 件を選ぶ] [3: 変化後の安定度で震度を再計算し、攻撃利得・補強利得・震源を求める]
//         [4: SeismicScore を求める] [5: 強さの床を満たす候補から最大を選ぶ（同点は入力順）],
//   引数: [graph: 検証するグラフ] [analysis: 元の局面の震度] [candidates: 候補手の列] [config: 震度計算の設定],
//   戻り値: [selection: 選んだ候補と各候補の評価],
//   副作用: [なし],
//   エラー: [変化の未知の id・範囲外の変化量・非有限の基本価値は std::invalid_argument],
//   補足: [root_top_n 件の外の候補は評価しない（evaluated が false、score は 0、eligible は false）]
// }
SeismicSelection select_seismic_candidate(const StructuralGraph& graph, const SeismicAnalysis& analysis,
                                          const std::vector<CandidateEffect>& candidates, const SeismicConfig& config) {
    validate_graph(graph, config);
    const GraphIndex index = build_index(graph);
    for (const CandidateEffect& candidate : candidates)
        validate_candidate(candidate, index);

    SeismicSelection selection;
    selection.scores.resize(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i)
        selection.scores[i].index = i;
    if (candidates.empty())
        return selection;

    // 基本価値の高い順（同点は入力順）に上位 root_top_n 件だけを震度で測る
    std::vector<std::size_t> ranked(candidates.size());
    std::iota(ranked.begin(), ranked.end(), std::size_t{0});
    std::stable_sort(ranked.begin(), ranked.end(), [&candidates](const std::size_t lhs, const std::size_t rhs) {
        return candidates[lhs].base_value > candidates[rhs].base_value;
    });
    const std::size_t evaluated_count = std::min(config.root_top_n, ranked.size());
    for (std::size_t rank = 0; rank < evaluated_count; ++rank)
        selection.scores[ranked[rank]].evaluated = true;

    const std::vector<std::size_t> origins = select_origins(graph, config);
    const std::vector<Probe> probes = active_probes(config);

    for (std::size_t i = 0; i < candidates.size(); ++i) {
        CandidateScore& score = selection.scores[i];
        const CandidateEffect& candidate = candidates[i];
        score.eligible = score.evaluated && candidate.base_value >= config.strength_floor;
        if (!score.evaluated)
            continue;

        // 変化後の安定度（同じノードへの変化は加算し、[0, 1] に丸める）
        std::vector<double> changed = index.stability;
        for (const StabilityChange& change : candidate.changes) {
            const std::size_t at = find_node_index(index, change.node);
            changed[at] = clamp_unit(changed[at] + change.delta);
        }
        const MapBuild after = build_map(graph, index, changed, origins, probes, config, false);

        double attack = 0.0;
        double reinforcement = 0.0;
        double best_rise = 0.0;
        for (const SeismicMapEntry& entry : after.map) {
            const std::size_t at = find_node_index(index, entry.node);
            // 元の局面の震度は analysis から取る。地点が無ければ入力の不整合として拒否する
            const auto before =
                std::find_if(analysis.map.begin(), analysis.map.end(),
                             [&entry](const SeismicMapEntry& known) { return known.node == entry.node; });
            if (before == analysis.map.end())
                throw std::invalid_argument("analysis が現在のグラフの震度と一致しません");
            const double delta = entry.intensity - before->intensity;
            if (graph.nodes[at].own) {
                // 自陣の震度が下がった分が補強利得
                reinforcement += std::max(0.0, -delta);
            } else {
                // 敵側の震度が上がった分が攻撃利得。最も上がった地点を震源にする
                attack += std::max(0.0, delta);
                if (delta > best_rise) {
                    best_rise = delta;
                    score.epicenter = entry.node;
                }
            }
        }
        score.attack_gain = attack;
        score.reinforcement_gain = reinforcement;
        score.score = config.alpha * attack + config.beta * reinforcement + config.gamma * candidate.base_value;
    }

    // 強さの床を満たす候補から SeismicScore 最大を選ぶ（同点は入力順で先）
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const CandidateScore& score = selection.scores[i];
        if (!score.eligible)
            continue;
        if (!selection.chosen || score.score > selection.scores[*selection.chosen].score)
            selection.chosen = i;
    }
    return selection;
}

} // namespace kadoka::seismic
