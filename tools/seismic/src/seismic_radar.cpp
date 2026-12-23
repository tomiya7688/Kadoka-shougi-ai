#include "kadoka/seismic/seismic_radar.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>

namespace kadoka::seismic {

namespace {

// 数値の許容差。これより小さい損傷は無いものとして扱う（仮の値、#390）
constexpr double kDamageEpsilon = 1e-12;

// 固定 probe の種類の数（固定順の全体）
constexpr int kProbeKindCount = 6;

// {
//   責務: "有限かつ [low, high] に入るかを確かめ、外れていれば invalid_argument を投げる",
//   引数: {"value": "検査する値", "low": "下限", "high": "上限", "name": "項目名（エラー文に使う）"},
//   戻り値: "なし",
//   副作用: "なし",
//   エラー: "範囲外・NaN・Inf なら std::invalid_argument"
// }
void require_in_range(double value, double low, double high, const std::string& name) {
    if (!std::isfinite(value) || value < low || value > high) {
        throw std::invalid_argument(name + " が範囲外です");
    }
}

// {
//   責務: "整数が [low, high] に入るかを確かめ、外れていれば invalid_argument を投げる",
//   引数: {"value": "検査する値", "low": "下限", "high": "上限", "name": "項目名（エラー文に使う）"},
//   戻り値: "なし",
//   副作用: "なし",
//   エラー: "範囲外なら std::invalid_argument"
// }
void require_int_in_range(int value, int low, int high, const std::string& name) {
    if (value < low || value > high) {
        throw std::invalid_argument(name + " が範囲外です");
    }
}

// {
//   責務: "脆さ（1 - 安定度）を返す",
//   引数: {"node": "構造ノード（検査済み）"},
//   戻り値: "脆さ（[0,1]）",
//   副作用: "なし",
//   エラー: "なし"
// }
double fragility_of(const StructuralNode& node) {
    return 1.0 - node.stability;
}

// {
//   責務: "probe の種類が、その種類の構造ノードに作用するかを返す（固定の対応表）",
//   処理: ["1: probe の種類に対応する構造特徴の種類を選ぶ", "2: ノードの種類と一致するかを返す"],
//   引数: {"kind": "probe の種類", "type": "構造ノードの種類"},
//   戻り値: "作用するなら true",
//   副作用: "なし",
//   エラー: "なし"
// }
bool probe_targets(ProbeKind kind, StructuralFeatureType type) {
    switch (kind) {
    case ProbeKind::ControlPressure:
        return type == StructuralFeatureType::SquareControl;
    case ProbeKind::DefenderRemoval:
        return type == StructuralFeatureType::Defender;
    case ProbeKind::AttackerAddition:
        return type == StructuralFeatureType::Attacker;
    case ProbeKind::LineOpenClose:
        return type == StructuralFeatureType::OpenLine;
    case ProbeKind::KeySquareOccupation:
        return type == StructuralFeatureType::KingZoneCover;
    case ProbeKind::MobilityReduction:
        return type == StructuralFeatureType::PieceMobility;
    }
    return false;
}

// {
//   責務: "グラフのノード id から添字への対応を作る",
//   処理: ["1: 入力の順に id と添字を対応させる"],
//   引数: {"graph": "検査済みの構造グラフ"},
//   戻り値: "id をキーとする添字の対応表",
//   副作用: "なし",
//   エラー: "なし（検査済みを前提とする）"
// }
std::map<StructuralNodeId, std::size_t> index_by_id(const StructuralGraph& graph) {
    std::map<StructuralNodeId, std::size_t> index;
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        index[graph.nodes[i].id] = i;
    }
    return index;
}

// {
//   責務: "1地点の probe 平均の震度を、重要地点の結果にまとめる",
//   処理: ["1: 各 probe の局所損傷・伝播損傷・増幅率の平均を取る", "2: 深さと広がりは最大を取る", "3: 震度と安定予備力を作る"],
//   引数: {"square": "地点", "results": "各 probe の結果（空でない）"},
//   戻り値: "SquareSeismic",
//   副作用: "なし",
//   エラー: "なし"
// }
SquareSeismic average_square(int square, const std::vector<SeismicResult>& results) {
    SquareSeismic out;
    out.square = square;
    const double count = static_cast<double>(results.size());
    double local_sum = 0.0;
    double propagated_sum = 0.0;
    double amplification_sum = 0.0;
    for (const SeismicResult& r : results) {
        local_sum += r.local_damage;
        propagated_sum += r.propagated_damage;
        amplification_sum += r.amplification;
        out.result.propagation_depth = std::max(out.result.propagation_depth, r.propagation_depth);
        out.result.propagation_breadth = std::max(out.result.propagation_breadth, r.propagation_breadth);
    }
    out.result.local_damage = local_sum / count;
    out.result.propagated_damage = propagated_sum / count;
    out.result.amplification = amplification_sum / count;
    // 震度は E_p[局所損傷+伝播損傷] の平均
    out.intensity = (local_sum + propagated_sum) / count;
    // 安定予備力は仮の式（1 - 震度 を [0,1] に収める。#390）
    out.stability_reserve = std::max(0.0, 1.0 - out.intensity);
    return out;
}

// {
//   責務: "脆いノードから依存辺を有界に辿り、断層線を深さ優先で集める",
//   処理: [
//     "1: 経路の末尾から、脆さが閾値以上で経路に無い依存先へ辺をたどる",
//     "2: 伸ばせない経路で、2ノード以上なら断層線として記録する",
//     "3: 経路の長さが max_depth+1 に達したら伸ばさない",
//     "4: 記録が kMaxFaultLines に達したら止める"
//   ],
//   引数: {
//     "graph": "検査済みの構造グラフ",
//     "index": "id から添字への対応",
//     "path": "現在の経路（添字）",
//     "threshold": "脆さの下限",
//     "max_depth": "伝播の深さ",
//     "lines": "記録先の断層線"
//   },
//   戻り値: "なし",
//   副作用: "lines に断層線を追加する",
//   エラー: "なし"
// }
void collect_fault_lines(const StructuralGraph& graph, const std::map<StructuralNodeId, std::size_t>& index,
                         std::vector<std::size_t>& path, double threshold, int max_depth,
                         std::vector<FaultLine>& lines) {
    if (lines.size() >= kMaxFaultLines) {
        return;
    }
    bool extended = false;
    if (static_cast<int>(path.size()) <= max_depth) {
        const std::size_t tail = path.back();
        for (const StructuralEdge& edge : graph.edges) {
            if (edge.support != graph.nodes[tail].id) {
                continue;
            }
            const std::size_t next = index.at(edge.dependent);
            const bool in_path = std::find(path.begin(), path.end(), next) != path.end();
            if (in_path || fragility_of(graph.nodes[next]) < threshold) {
                continue;
            }
            extended = true;
            path.push_back(next);
            collect_fault_lines(graph, index, path, threshold, max_depth, lines);
            path.pop_back();
            if (lines.size() >= kMaxFaultLines) {
                return;
            }
        }
    }
    if (!extended && path.size() >= 2) {
        FaultLine line;
        double sum = 0.0;
        for (std::size_t i : path) {
            line.nodes.push_back(graph.nodes[i].id);
            sum += fragility_of(graph.nodes[i]);
        }
        line.strength = sum / static_cast<double>(path.size());
        lines.push_back(line);
    }
}

} // namespace

// {
//   責務: "構造グラフの範囲（地点 0〜80、安定度・結合が [0,1]、ノード id の重複なし、辺の参照先が存在し自己ループなし）を検査する",
//   処理: ["1: ノードの id の重複と地点・安定度の範囲を確かめる", "2: 辺の参照先の存在・結合の範囲・自己ループを確かめる"],
//   引数: {"graph": "検査する構造グラフ"},
//   戻り値: "なし",
//   副作用: "なし",
//   エラー: "範囲外・重複・未知の id・自己ループがあれば std::invalid_argument"
// }
void validate_structural_graph(const StructuralGraph& graph) {
    std::map<StructuralNodeId, bool> seen;
    for (const StructuralNode& node : graph.nodes) {
        if (seen.count(node.id) != 0) {
            throw std::invalid_argument("ノード id が重複しています");
        }
        seen[node.id] = true;
        require_int_in_range(node.square, 0, kSquareCount - 1, "square");
        require_in_range(node.stability, 0.0, 1.0, "stability");
    }
    for (const StructuralEdge& edge : graph.edges) {
        if (seen.count(edge.support) == 0 || seen.count(edge.dependent) == 0) {
            throw std::invalid_argument("辺が未知のノード id を参照しています");
        }
        if (edge.support == edge.dependent) {
            throw std::invalid_argument("自己ループの辺は扱えません");
        }
        require_in_range(edge.coupling, 0.0, 1.0, "coupling");
    }
}

// {
//   責務: "SeismicConfig の範囲（上限・下限・有限値）を検査する",
//   処理: ["1: 重要地点・probe 数・伝播の深さが範囲内か確かめる", "2: 大きさ・閾値が有限で範囲内か確かめる"],
//   引数: {"config": "検査する設定"},
//   戻り値: "なし",
//   副作用: "なし",
//   エラー: "範囲外があれば std::invalid_argument"
// }
void validate_config(const SeismicConfig& config) {
    require_int_in_range(config.important_squares, 1, kMaxImportantSquares, "important_squares");
    require_int_in_range(config.probes_per_square, 1, kMaxProbesPerSquare, "probes_per_square");
    require_int_in_range(config.propagation_depth, 1, kMaxPropagationDepth, "propagation_depth");
    if (!std::isfinite(config.probe_magnitude) || config.probe_magnitude <= 0.0 || config.probe_magnitude > 1.0) {
        throw std::invalid_argument("probe_magnitude が範囲外です");
    }
    require_in_range(config.fault_threshold, 0.0, 1.0, "fault_threshold");
}

// {
//   責務: "固定の probe 集合の先頭 count 個を、固定順で返す",
//   処理: ["1: count が [1,4] か確かめる", "2: 固定順の6種の先頭 count 個を magnitude つきで作る"],
//   引数: {"count": "probe の数（[1,4]）", "magnitude": "大きさ（(0,1]）"},
//   戻り値: "固定順の probe の一覧",
//   副作用: "なし",
//   エラー: "範囲外があれば std::invalid_argument"
// }
std::vector<Probe> fixed_probe_set(int count, double magnitude) {
    require_int_in_range(count, 1, kMaxProbesPerSquare, "count");
    if (!std::isfinite(magnitude) || magnitude <= 0.0 || magnitude > 1.0) {
        throw std::invalid_argument("magnitude が範囲外です");
    }
    std::vector<Probe> probes;
    for (int k = 0; k < count && k < kProbeKindCount; ++k) {
        probes.push_back(Probe{static_cast<ProbeKind>(k), magnitude});
    }
    return probes;
}

// {
//   責務: "1つの probe を1地点に加え、依存辺を有界に伝播させた震度の内訳を返す",
//   処理: [
//     "1: probe の種類に対応する構造ノードのうち、地点が一致するものに magnitude*脆さ の局所損傷を与える",
//     "2: 損傷を持つノードから依存辺を通って、結合*脆さ の損傷を次の層へ伝える",
//     "3: max_depth 層で止める（無限の伝播はしない）",
//     "4: 局所損傷・伝播損傷・増幅率・深さ・広がりをまとめる"
//   ],
//   引数: {"graph": "検査済みの構造グラフ", "square": "摂動を加える地点", "probe": "摂動", "max_depth": "伝播の深さ（[1,3]）"},
//   戻り値: "SeismicResult",
//   副作用: "なし（グラフは変更しない）",
//   エラー: "範囲外の地点・max_depth・probe があれば std::invalid_argument"
// }
SeismicResult apply_probe(const StructuralGraph& graph, int square, const Probe& probe, int max_depth) {
    validate_structural_graph(graph);
    require_int_in_range(square, 0, kSquareCount - 1, "square");
    require_int_in_range(max_depth, 1, kMaxPropagationDepth, "max_depth");
    require_in_range(probe.magnitude, 0.0, 1.0, "magnitude");
    if (probe.magnitude <= 0.0) {
        throw std::invalid_argument("magnitude が範囲外です");
    }

    const std::size_t n = graph.nodes.size();
    const auto index = index_by_id(graph);
    SeismicResult result;

    // 層ごとの損傷（添字順に持つ）
    std::vector<double> frontier(n, 0.0);
    double local = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const StructuralNode& node = graph.nodes[i];
        if (node.square == square && probe_targets(probe.kind, node.type)) {
            const double damage = probe.magnitude * fragility_of(node);
            frontier[i] = damage;
            local += damage;
        }
    }
    result.local_damage = local;

    // 伝播: 層の数は max_depth で止める。損傷を受けたノードは一度ずつ数える
    std::vector<bool> reached(n, false);
    double propagated = 0.0;
    int depth = 0;
    for (int layer = 1; layer <= max_depth; ++layer) {
        std::vector<double> next(n, 0.0);
        for (const StructuralEdge& edge : graph.edges) {
            const std::size_t from = index.at(edge.support);
            const std::size_t to = index.at(edge.dependent);
            if (frontier[from] <= kDamageEpsilon) {
                continue;
            }
            // 1ノードの損傷は 1 を超えない（仮の上限、#390）
            const double add = frontier[from] * edge.coupling * fragility_of(graph.nodes[to]);
            next[to] = std::min(1.0, next[to] + add);
        }
        double layer_sum = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            if (next[i] > kDamageEpsilon) {
                layer_sum += next[i];
                reached[i] = true;
            }
        }
        if (layer_sum <= kDamageEpsilon) {
            break;
        }
        propagated += layer_sum;
        depth = layer;
        frontier = next;
    }
    result.propagated_damage = propagated;
    result.propagation_depth = depth;
    result.propagation_breadth = static_cast<int>(std::count(reached.begin(), reached.end(), true));
    result.amplification = local > kDamageEpsilon ? (local + propagated) / local : 0.0;
    return result;
}

// {
//   責務: "重要地点の震度・断層線・震源を、決定的な順序で作る",
//   処理: [
//     "1: 設定と構造グラフを検査する",
//     "2: 地点ごとの脆さの合計を求め、多い順（同点は地点の小さい順）に重要地点を選ぶ",
//     "3: 重要地点ごとに固定 probe を適用し、平均の震度を作る",
//     "4: 脆さが閾値以上のノードから依存辺を有界に辿り、2ノード以上の断層線を作る",
//     "5: 最大震度の地点を震源にする（震度が0なら空）"
//   ],
//   引数: {"graph": "構造グラフ", "config": "設定"},
//   戻り値: "SeismicMap",
//   副作用: "なし",
//   エラー: "グラフ・設定の範囲外があれば std::invalid_argument"
// }
SeismicMap build_seismic_map(const StructuralGraph& graph, const SeismicConfig& config) {
    validate_structural_graph(graph);
    validate_config(config);

    // 地点ごとの脆さの合計と、ノードが存在する地点
    std::vector<double> fragility_sum(kSquareCount, 0.0);
    std::vector<bool> has_node(kSquareCount, false);
    for (const StructuralNode& node : graph.nodes) {
        fragility_sum[node.square] += fragility_of(node);
        has_node[node.square] = true;
    }
    std::vector<int> candidates;
    for (int s = 0; s < kSquareCount; ++s) {
        if (has_node[s]) {
            candidates.push_back(s);
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [&](int a, int b) {
        if (fragility_sum[a] != fragility_sum[b]) {
            return fragility_sum[a] > fragility_sum[b];
        }
        return a < b;
    });
    if (static_cast<int>(candidates.size()) > config.important_squares) {
        candidates.resize(static_cast<std::size_t>(config.important_squares));
    }

    SeismicMap map;
    const std::vector<Probe> probes = fixed_probe_set(config.probes_per_square, config.probe_magnitude);
    for (int square : candidates) {
        std::vector<SeismicResult> results;
        results.reserve(probes.size());
        for (const Probe& probe : probes) {
            results.push_back(apply_probe(graph, square, probe, config.propagation_depth));
        }
        map.squares.push_back(average_square(square, results));
    }

    // 断層線: 脆い重要地点のノードのうち、脆い支えを持たないものを起点に依存辺を有界に辿る（経路の重複を避ける）
    const auto index = index_by_id(graph);
    std::vector<bool> fragile_supported(graph.nodes.size(), false);
    for (const StructuralEdge& edge : graph.edges) {
        if (fragility_of(graph.nodes[index.at(edge.support)]) >= config.fault_threshold) {
            fragile_supported[index.at(edge.dependent)] = true;
        }
    }
    for (int square : candidates) {
        for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
            if (graph.nodes[i].square != square || fragility_of(graph.nodes[i]) < config.fault_threshold ||
                fragile_supported[i]) {
                continue;
            }
            std::vector<std::size_t> path{i};
            collect_fault_lines(graph, index, path, config.fault_threshold, config.propagation_depth, map.fault_lines);
        }
    }

    // 震源: 最大震度（同点は地点の小さい順）。震度が0なら空
    for (const SquareSeismic& s : map.squares) {
        if (s.intensity <= kDamageEpsilon) {
            continue;
        }
        if (!map.epicenter.has_value()) {
            map.epicenter = s.square;
            continue;
        }
        const auto best = std::find_if(map.squares.begin(), map.squares.end(),
                                       [&](const SquareSeismic& t) { return t.square == *map.epicenter; });
        if (s.intensity > best->intensity || (s.intensity == best->intensity && s.square < *map.epicenter)) {
            map.epicenter = s.square;
        }
    }
    return map;
}

} // namespace kadoka::seismic
