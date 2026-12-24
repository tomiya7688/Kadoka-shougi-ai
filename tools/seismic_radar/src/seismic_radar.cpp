#include "kadoka/seismic/seismic_radar.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::seismic {

namespace {

// 節点数の上限（#390 の有界性の要求）
constexpr std::size_t kMaxNodes = 256;
// 升の番号の上限（9x9 の添字）
constexpr int kMaxSquare = 80;
// 断層線の列挙数の上限（#390 の有界性の要求）
constexpr std::size_t kMaxEnumeratedPaths = 4096;
// 1升あたりの probe の数の上限（#390 の v0 の既定値）
constexpr int kMaxProbesPerSquare = 4;
// 根の候補数の上限（#390 の root_top_n の既定値）
constexpr int kMaxRootTopN = 8;

// 辺の行き先と伝わりやすさ
struct Arc {
    // 行き先の節点の添字（節点の識別子の昇順）
    std::size_t to = 0;
    // 伝わりやすさ（[0,1]）
    double coupling = 0.0;
};

// 向きごとの隣接表（添字 0: Forward, 1: Backward, 2: Both）
using AdjacencyTable = std::vector<std::vector<Arc>>;

/* {
  "責務": "[require: 条件が偽なら invalid_argument を投げる内部補助]",
  "処理": "[1: 条件が真なら何もしない] [2: 偽なら与えた説明を付けて invalid_argument を投げる]",
  "引数": "[condition: 満たすべき条件] [message: 違反時の説明]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[condition が偽の場合は invalid_argument]"
} */
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

/* {
  "責務": "[is_unit: 値が有限で [0,1] の範囲にあるかを返す内部補助]",
  "処理": "[1: 有限かを確かめる] [2: 0以上1以下かを確かめる]",
  "引数": "[value: 検査する値]",
  "戻り値": "[ok: 有限で [0,1] の範囲なら真]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool is_unit(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/* {
  "責務": "[validate_params: 震度レーダーの調整値が範囲内かを確かめる内部補助]",
  "処理": "[1: 各調整値を範囲と照らす] [2: 範囲外なら invalid_argument を投げる]",
  "引数": "[params: 検査する調整値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の値は invalid_argument]"
} */
void validate_params(const SeismicParams& params) {
    require(is_unit(params.probe_magnitude), "probe_magnitude は [0,1] の有限値であること");
    require(params.propagation_depth >= 1 && params.propagation_depth <= 3,
            "propagation_depth は 1 以上 3 以下であること");
    require(std::isfinite(params.collapse_threshold) && params.collapse_threshold >= 0.0 &&
                params.collapse_threshold < 1.0,
            "collapse_threshold は [0,1) の有限値であること");
    require(params.important_squares >= 1, "important_squares は 1 以上であること");
    require(params.probes_per_square >= 1 && params.probes_per_square <= kMaxProbesPerSquare,
            "probes_per_square は 1 以上 4 以下であること");
    require(is_unit(params.fault_threshold), "fault_threshold は [0,1] の有限値であること");
    require(params.fault_lines_max >= 1, "fault_lines_max は 1 以上であること");
    require(std::isfinite(params.alpha) && params.alpha >= 0.0, "alpha は 0 以上の有限値であること");
    require(std::isfinite(params.beta) && params.beta >= 0.0, "beta は 0 以上の有限値であること");
    require(std::isfinite(params.gamma) && params.gamma >= 0.0, "gamma は 0 以上の有限値であること");
    require(std::isfinite(params.strength_floor) && params.strength_floor >= -1.0 && params.strength_floor <= 1.0,
            "strength_floor は [-1,1] の有限値であること");
    require(params.root_top_n >= 1 && params.root_top_n <= kMaxRootTopN, "root_top_n は 1 以上 8 以下であること");
}

/* {
  "責務": "[probe_direction: 摂動の種類ごとに、摂動が依存辺をたどる向きを返す]",
  "処理": "[1: ControlPressure と LineOpenClose は両方向] [2: DefenderRemoval は支えから依存先へ] [3: AttackerAddition は依存先から支えへ]",
  "引数": "[kind: 摂動の種類]",
  "戻り値": "[direction: 伝播の向き]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
PropagationDirection probe_direction(ProbeKind kind) {
    switch (kind) {
    case ProbeKind::ControlPressure:
        return PropagationDirection::Both;
    case ProbeKind::DefenderRemoval:
        return PropagationDirection::Forward;
    case ProbeKind::AttackerAddition:
        return PropagationDirection::Backward;
    case ProbeKind::LineOpenClose:
        return PropagationDirection::Both;
    }
    return PropagationDirection::Both;
}

/* {
  "責務": "[build_adjacency: 辺を節点の添字の隣接表に変換し、向きごとに持つ]",
  "処理": "[1: 支えから依存先への Arc を Forward に入れる] [2: 逆向きの Arc を Backward に入れる] [3: Both は両方を連結する] [4: 各表を行き先の添字の昇順に並べる]",
  "引数": "[graph: 検査済みの構造グラフ] [node_count: 節点の数] [sorted_ids: 節点の識別子の昇順]",
  "戻り値": "[tables: 向きごとの隣接表（Forward・Backward・Both の順）]",
  "副作用": "[なし]",
  "エラー": "[なし（入力は検査済みであること）]",
  "補足": "[Both は Forward と Backward の辺を両方含む。同じ行き先が重なっても最大の値だけを使う]"
} */
std::vector<AdjacencyTable> build_adjacency(const StructuralGraph& graph, std::size_t node_count,
                                            const std::vector<std::uint32_t>& sorted_ids) {
    AdjacencyTable forward(node_count);
    AdjacencyTable backward(node_count);
    for (const StructuralEdge& edge : graph.edges) {
        // 節点の識別子から添字を求める（検査済みなので必ず見つかる）
        const auto support = static_cast<std::size_t>(
            std::lower_bound(sorted_ids.begin(), sorted_ids.end(), edge.support) - sorted_ids.begin());
        const auto dependent = static_cast<std::size_t>(
            std::lower_bound(sorted_ids.begin(), sorted_ids.end(), edge.dependent) - sorted_ids.begin());
        forward[support].push_back(Arc{dependent, edge.coupling});
        backward[dependent].push_back(Arc{support, edge.coupling});
    }
    AdjacencyTable both(node_count);
    for (std::size_t i = 0; i < node_count; ++i) {
        both[i] = forward[i];
        both[i].insert(both[i].end(), backward[i].begin(), backward[i].end());
        auto by_target = [](const Arc& a, const Arc& b) {
            return a.to < b.to || (a.to == b.to && a.coupling > b.coupling);
        };
        std::sort(forward[i].begin(), forward[i].end(), by_target);
        std::sort(backward[i].begin(), backward[i].end(), by_target);
        std::sort(both[i].begin(), both[i].end(), by_target);
    }
    return {forward, backward, both};
}

/* {
  "責務": "[propagate_shock: 1つの節点への摂動を、深さ上限つきで依存辺に沿って伝播させ、結果を返す]",
  "処理": "[1: 局所の損傷を magnitude と安定度の不足から求める] [2: 各層で、前の層の伝わりの値から辺の先の値を更新する（最大積）] [3: 更新された節点の損傷が閾値を超えた層を深さとして記録する] [4: 層の数は depth で打ち切る] [5: 摂動した節点以外の損傷の合計と閾値超えの数を数える] [6: 増幅率を（局所+伝播）/局所で求める（局所が0なら0）]",
  "引数": "[origin: 摂動する節点の添字] [table: 向きに対応する隣接表] [stability: 節点ごとの安定度] [magnitude: 摂動の大きさ] [depth: 伝播の深さ上限] [threshold: 崩壊とみなす損傷の下限]",
  "戻り値": "[result: 局所の損傷・伝播の損傷・増幅率・深さ・広がり]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[伝播は節点の値だけを読み、局面は変えない。深さは depth で止まるため無限の伝播はしない]"
} */
SeismicResult propagate_shock(std::size_t origin, const AdjacencyTable& table, const std::vector<double>& stability,
                              double magnitude, int depth, double threshold) {
    const std::size_t n = stability.size();
    // 摂動した節点の局所の損傷（安定度が低いほど大きい）
    const double local = magnitude * (1.0 - stability[origin]);

    // 各節点への伝わりの最大値（摂動した節点は 1）
    std::vector<double> transmission(n, 0.0);
    transmission[origin] = 1.0;
    std::vector<std::size_t> frontier{origin};
    int deepest = 0;

    for (int layer = 1; layer <= depth && !frontier.empty(); ++layer) {
        // 前の層の値を基に更新し、同じ層の中で順序の影響を受けないようにする
        std::vector<double> next = transmission;
        std::vector<std::size_t> next_frontier;
        std::vector<bool> changed(n, false);
        for (std::size_t z : frontier) {
            for (const Arc& arc : table[z]) {
                const double candidate = transmission[z] * arc.coupling;
                if (candidate > next[arc.to]) {
                    next[arc.to] = candidate;
                    if (!changed[arc.to]) {
                        changed[arc.to] = true;
                        next_frontier.push_back(arc.to);
                    }
                }
            }
        }
        // 閾値を超えた損傷が出た層を伝播の深さとする
        for (std::size_t y : next_frontier) {
            if (local * next[y] * (1.0 - stability[y]) > threshold) {
                deepest = layer;
            }
        }
        transmission = std::move(next);
        frontier = std::move(next_frontier);
    }

    SeismicResult result;
    result.local_damage = local;
    result.propagation_depth = deepest;
    for (std::size_t y = 0; y < n; ++y) {
        if (y == origin) {
            continue;
        }
        const double damage = local * transmission[y] * (1.0 - stability[y]);
        result.propagated_damage += damage;
        if (damage > threshold) {
            ++result.propagation_breadth;
        }
    }
    result.amplification = local > 0.0 ? (local + result.propagated_damage) / local : 0.0;
    return result;
}

/* {
  "責務": "[enumerate_fault_lines: 閾値以上の節点を支えの辺でたどり、断層線の候補を列挙する]",
  "処理": "[1: 閾値以上の節点を開始点にする（識別子の昇順）] [2: 支えから依存先へ、閾値以上の節点だけを、深さ上限まで重ならずにたどる] [3: 長さ2以上の経路を記録する] [4: 列挙数が上限に達したら止める]",
  "引数": "[table: Forward の隣接表] [intensity: 節点ごとの SeismicIntensity] [threshold: 高震度とみなす下限] [max_nodes: 経路の節点数の上限] [sorted_ids: 節点の識別子の昇順]",
  "戻り値": "[lines: 経路（添字の列）と平均スコアの一覧]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[列挙数は kMaxEnumeratedPaths で有界にする]"
} */
std::vector<FaultLine> enumerate_fault_lines(const AdjacencyTable& table, const std::vector<double>& intensity,
                                             double threshold, std::size_t max_nodes,
                                             const std::vector<std::uint32_t>& sorted_ids) {
    const std::size_t n = intensity.size();
    std::vector<FaultLine> lines;
    std::vector<std::size_t> path;
    std::vector<bool> on_path(n, false);

    // 深さ優先で経路を伸ばす（再帰の深さは max_nodes 以下）
    auto extend = [&](auto&& self, std::size_t node) -> void {
        if (lines.size() >= kMaxEnumeratedPaths) {
            return;
        }
        for (const Arc& arc : table[node]) {
            if (lines.size() >= kMaxEnumeratedPaths) {
                return;
            }
            if (on_path[arc.to] || intensity[arc.to] < threshold || path.size() >= max_nodes) {
                continue;
            }
            path.push_back(arc.to);
            on_path[arc.to] = true;
            // 長さ2以上の経路を記録する
            double sum = 0.0;
            FaultLine line;
            for (std::size_t index : path) {
                sum += intensity[index];
                line.path.push_back(sorted_ids[index]);
            }
            line.score = sum / static_cast<double>(path.size());
            lines.push_back(std::move(line));
            self(self, arc.to);
            on_path[arc.to] = false;
            path.pop_back();
        }
    };

    for (std::size_t start = 0; start < n && lines.size() < kMaxEnumeratedPaths; ++start) {
        if (intensity[start] < threshold) {
            continue;
        }
        path.assign(1, start);
        on_path.assign(n, false);
        on_path[start] = true;
        extend(extend, start);
    }
    return lines;
}

/* {
  "責務": "[find_node_index: 節点の識別子から、SeismicMap の節点の添字を引く内部補助]",
  "処理": "[1: 識別子の昇順の一覧から二分探索する] [2: 見つからなければ out_of_range を投げる]",
  "引数": "[nodes: SeismicMap の節点（識別子の昇順）] [node_id: 探す識別子]",
  "戻り値": "[index: 節点の添字]",
  "副作用": "[なし]",
  "エラー": "[未知の識別子は out_of_range]"
} */
std::size_t find_node_index(const std::vector<NodeSeismic>& nodes, std::uint32_t node_id) {
    auto it = std::lower_bound(nodes.begin(), nodes.end(), node_id,
                               [](const NodeSeismic& node, std::uint32_t id) { return node.node_id < id; });
    if (it == nodes.end() || it->node_id != node_id) {
        throw std::out_of_range("未知の節点の識別子が参照された");
    }
    return static_cast<std::size_t>(it - nodes.begin());
}

} // namespace

/* {
  "責務": "[probe_kind_name: 摂動の種類の機械名を返す]",
  "処理": "[1: 種類ごとの固定の名前を返す]",
  "引数": "[kind: 摂動の種類]",
  "戻り値": "[name: 機械名（静的な領域）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::string_view probe_kind_name(ProbeKind kind) {
    switch (kind) {
    case ProbeKind::ControlPressure:
        return "control_pressure";
    case ProbeKind::DefenderRemoval:
        return "defender_removal";
    case ProbeKind::AttackerAddition:
        return "attacker_addition";
    case ProbeKind::LineOpenClose:
        return "line_open_close";
    }
    return "unknown";
}

/* {
  "責務": "[fixed_probe_set: 固定の順序の ProbeSet の先頭 count 件を返す]",
  "処理": "[1: count が 1 以上 4 以下か確かめ、外れたら invalid_argument] [2: 固定の順序（ControlPressure・DefenderRemoval・AttackerAddition・LineOpenClose）の先頭 count 件を返す]",
  "引数": "[count: 1升あたりの probe の数（1以上4以下）]",
  "戻り値": "[kinds: 摂動の種類の列]",
  "副作用": "[なし]",
  "エラー": "[count が 1 未満または 4 を超える場合は invalid_argument]"
} */
std::vector<ProbeKind> fixed_probe_set(int count) {
    require(count >= 1 && count <= kMaxProbesPerSquare, "count は 1 以上 4 以下であること");
    const std::vector<ProbeKind> all{ProbeKind::ControlPressure, ProbeKind::DefenderRemoval,
                                     ProbeKind::AttackerAddition, ProbeKind::LineOpenClose};
    return std::vector<ProbeKind>(all.begin(), all.begin() + count);
}

/* {
  "責務": "[analyze_seismic: 構造グラフから、固定 ProbeSet の伝播で SeismicMap と FaultLine を求める]",
  "処理": "[1: グラフと調整値を検査する] [2: 節点の識別子の昇順に並べ、辺を向きごとの隣接表にする] [3: 節点と probe ごとに、局所の損傷と有界な層の伝播を求める] [4: 節点の震度を probe の平均で求め、StabilityReserve を作る] [5: 升ごとの最大震度から重要な升を選ぶ] [6: 震度が閾値以上の節点を支えの辺でたどり、断層線を列挙して上位を残す]",
  "引数": "[graph: 構造グラフ] [params: 調整値]",
  "戻り値": "[analysis: 震度地図と断層線]",
  "副作用": "[なし]",
  "エラー": "[節点や辺が不正（識別子の重複・範囲外の値・未知の節点・自己ループ）や調整値が範囲外の場合は invalid_argument。節点が256件を超える場合も invalid_argument]",
  "補足": "[伝播は Core の局面を変えず、節点の値だけを読む。探索の数は有界（深さ・断層線の列挙数の上限）で、無限の伝播はしない]"
} */
SeismicAnalysis analyze_seismic(const StructuralGraph& graph, const SeismicParams& params) {
    validate_params(params);
    require(graph.nodes.size() <= kMaxNodes, "節点は 256 件以下であること");

    // 節点を識別子の昇順に並べ、重複と値の範囲を確かめる
    std::vector<StructuralNode> nodes = graph.nodes;
    std::sort(nodes.begin(), nodes.end(), [](const StructuralNode& a, const StructuralNode& b) { return a.id < b.id; });
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        require(i == 0 || nodes[i - 1].id != nodes[i].id, "節点の識別子は一意であること");
        require(nodes[i].square >= 0 && nodes[i].square <= kMaxSquare, "升の番号は 0 以上 80 以下であること");
        require(is_unit(nodes[i].stability), "安定度は [0,1] の有限値であること");
    }
    std::vector<std::uint32_t> sorted_ids;
    std::vector<double> stability;
    sorted_ids.reserve(nodes.size());
    stability.reserve(nodes.size());
    for (const StructuralNode& node : nodes) {
        sorted_ids.push_back(node.id);
        stability.push_back(node.stability);
    }

    // 辺の端点が節点に存在し、自己ループでなく、伝わりやすさが範囲内かを確かめる
    for (const StructuralEdge& edge : graph.edges) {
        require(std::binary_search(sorted_ids.begin(), sorted_ids.end(), edge.support) &&
                    std::binary_search(sorted_ids.begin(), sorted_ids.end(), edge.dependent),
                "辺の端点は節点として存在すること");
        require(edge.support != edge.dependent, "辺の両端は異なること");
        require(is_unit(edge.coupling), "伝わりやすさは [0,1] の有限値であること");
    }

    const std::size_t n = nodes.size();
    const std::vector<AdjacencyTable> tables = build_adjacency(graph, n, sorted_ids);
    const std::vector<ProbeKind> probes = fixed_probe_set(params.probes_per_square);

    // 節点ごとに probe の結果を平均する
    std::vector<double> intensity(n, 0.0);
    SeismicAnalysis analysis;
    analysis.map.nodes.reserve(n);
    for (std::size_t origin = 0; origin < n; ++origin) {
        NodeSeismic node;
        node.node_id = sorted_ids[origin];
        node.stability = stability[origin];
        double sum_magnitude = 0.0;
        double sum_local = 0.0;
        double sum_propagated = 0.0;
        double sum_amplification = 0.0;
        for (ProbeKind kind : probes) {
            const auto direction = static_cast<std::size_t>(probe_direction(kind));
            const SeismicResult r = propagate_shock(origin, tables[direction], stability, params.probe_magnitude,
                                                    params.propagation_depth, params.collapse_threshold);
            // 深さと広がりは probe の最大、他は平均にする
            node.result.propagation_depth = std::max(node.result.propagation_depth, r.propagation_depth);
            node.result.propagation_breadth = std::max(node.result.propagation_breadth, r.propagation_breadth);
            sum_local += r.local_damage;
            sum_propagated += r.propagated_damage;
            sum_amplification += r.amplification;
            sum_magnitude += r.local_damage + r.propagated_damage;
        }
        const auto count = static_cast<double>(probes.size());
        node.result.local_damage = sum_local / count;
        node.result.propagated_damage = sum_propagated / count;
        node.result.amplification = sum_amplification / count;
        // SeismicIntensity は崩壊量（局所+伝播）の probe 平均
        node.intensity = sum_magnitude / count;
        // StabilityReserve は揺れても評価が変わらない強さ（[0,1] に頭打ち）
        node.stability_reserve = std::clamp(1.0 - node.intensity, 0.0, 1.0);
        intensity[origin] = node.intensity;
        analysis.map.nodes.push_back(node);
    }

    // 升ごとの最大震度を求め、震度の高い順に重要な升を残す
    std::map<int, double> square_max;
    for (std::size_t i = 0; i < n; ++i) {
        auto [it, inserted] = square_max.emplace(nodes[i].square, intensity[i]);
        if (!inserted) {
            it->second = std::max(it->second, intensity[i]);
        }
    }
    for (const auto& [square, value] : square_max) {
        analysis.map.squares.push_back(SquareIntensity{square, value});
    }
    std::sort(analysis.map.squares.begin(), analysis.map.squares.end(),
              [](const SquareIntensity& a, const SquareIntensity& b) {
                  return a.intensity > b.intensity || (a.intensity == b.intensity && a.square < b.square);
              });
    if (analysis.map.squares.size() > static_cast<std::size_t>(params.important_squares)) {
        analysis.map.squares.resize(static_cast<std::size_t>(params.important_squares));
    }

    // 高震度の節点を支えの辺でたどり、断層線を列挙する（深さは伝播の深さ+1 節点まで）
    std::vector<FaultLine> lines =
        enumerate_fault_lines(tables[0], intensity, params.fault_threshold,
                              static_cast<std::size_t>(params.propagation_depth) + 1, sorted_ids);
    std::sort(lines.begin(), lines.end(), [](const FaultLine& a, const FaultLine& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return a.path < b.path;
    });
    if (lines.size() > params.fault_lines_max) {
        lines.resize(params.fault_lines_max);
    }
    analysis.fault_lines = std::move(lines);
    return analysis;
}

/* {
  "責務": "[score_candidates: 根の候補ごとに、攻めの利得・震源・守りの利得・SeismicScore を求める]",
  "処理": "[1: 候補の数が root_top_n 以下か、各値が範囲内かを確かめる] [2: 断層線に含まれる節点ごとの最大の断層線スコアを作る] [3: 揺さぶる節点の強さ（震度と断層線スコアの大きい方）の最大を攻めの利得とし、その節点を震源にする] [4: 補強する節点ごとに min(補強量, 1 - 安定度) * 震度 を合計する] [5: alpha・beta・gamma で SeismicScore を求め、基礎評価が strength_floor 以上かを記録する]",
  "引数": "[analysis: analyze_seismic の結果] [candidates: 根の候補の効果] [params: 調整値]",
  "戻り値": "[scores: 候補ごとの CandidateScore（入力の順）]",
  "副作用": "[なし]",
  "エラー": "[候補が root_top_n を超える、補強量や基礎評価が範囲外、値が非有限の場合は invalid_argument。未知の節点を参照する場合は out_of_range]",
  "補足": "[候補ごとに震度を再計算しない。SeismicMap は根で一度だけ作り、候補間で共有する]"
} */
std::vector<CandidateScore> score_candidates(const SeismicAnalysis& analysis,
                                             std::span<const CandidateEffect> candidates, const SeismicParams& params) {
    validate_params(params);
    require(candidates.size() <= static_cast<std::size_t>(params.root_top_n), "候補の数は root_top_n 以下であること");

    const std::vector<NodeSeismic>& nodes = analysis.map.nodes;
    // 断層線に含まれる節点ごとの最大の断層線スコア
    std::vector<double> fault_best(nodes.size(), 0.0);
    for (const FaultLine& line : analysis.fault_lines) {
        for (std::uint32_t id : line.path) {
            const std::size_t index = find_node_index(nodes, id);
            fault_best[index] = std::max(fault_best[index], line.score);
        }
    }

    std::vector<CandidateScore> scores;
    scores.reserve(candidates.size());
    for (const CandidateEffect& effect : candidates) {
        require(is_unit(effect.reinforce_amount), "補強量は [0,1] の有限値であること");
        require(std::isfinite(effect.base_value) && effect.base_value >= -1.0 && effect.base_value <= 1.0,
                "基礎評価は [-1,1] の有限値であること");

        CandidateScore score;
        score.index = effect.index;
        score.base_value = effect.base_value;

        // 攻めの利得: 揺さぶった節点の強さの最大（震源はその節点）
        std::optional<std::uint32_t> epicenter;
        double best = -1.0;
        for (std::uint32_t id : effect.stimulated_nodes) {
            const std::size_t index = find_node_index(nodes, id);
            const double value = std::max(nodes[index].intensity, fault_best[index]);
            // 同点は識別子の小さい節点を震源にする
            if (!epicenter || value > best || (value == best && id < *epicenter)) {
                best = value;
                epicenter = id;
            }
        }
        if (epicenter) {
            score.attack_seismic_gain = best;
            score.epicenter = epicenter;
        }

        // 守りの利得: 補強できる量（安定度の不足まで）に震度を掛けた合計
        for (std::uint32_t id : effect.reinforced_nodes) {
            const std::size_t index = find_node_index(nodes, id);
            const double headroom = 1.0 - nodes[index].stability;
            score.reinforcement_gain += std::min(effect.reinforce_amount, headroom) * nodes[index].intensity;
        }

        score.seismic_score = params.alpha * score.attack_seismic_gain + params.beta * score.reinforcement_gain +
                              params.gamma * score.base_value;
        score.above_floor = score.base_value >= params.strength_floor;
        scores.push_back(score);
    }
    return scores;
}

/* {
  "責務": "[choose_candidate: 基礎評価の下限を満たす候補のうち、SeismicScore が最大のものを選ぶ]",
  "処理": "[1: above_floor が真の候補だけを対象にする] [2: SeismicScore の最大を選ぶ。同点は先に並ぶ候補（入力の順）を選ぶ] [3: 対象が無ければ nothing を返す]",
  "引数": "[scores: score_candidates の結果]",
  "戻り値": "[position: 選んだ候補の scores 内の位置。対象が無ければ nothing]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[下限を満たす候補が無い場合の扱い（既存の手へ戻すか、評価を外すか）は呼び出し側が決める]"
} */
std::optional<std::size_t> choose_candidate(std::span<const CandidateScore> scores) {
    std::optional<std::size_t> chosen;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (!scores[i].above_floor) {
            continue;
        }
        // 同点は先の候補を残すため、厳密に大きい時だけ置き換える
        if (!chosen || scores[i].seismic_score > scores[*chosen].seismic_score) {
            chosen = i;
        }
    }
    return chosen;
}

/* {
  "責務": "[summarize_telemetry: 震度解析の結果から telemetry の要約を求める]",
  "処理": "[1: 節点の伝播の深さ・広がり・増幅率・震度の最大を取る] [2: 節点数と断層線数を数える] [3: 節点が無ければ全て0のまま返す]",
  "引数": "[analysis: analyze_seismic の結果]",
  "戻り値": "[telemetry: 要約]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[Core の局面を読まず、解析結果の値だけから作る]"
} */
SeismicTelemetry summarize_telemetry(const SeismicAnalysis& analysis) {
    SeismicTelemetry telemetry;
    telemetry.node_count = analysis.map.nodes.size();
    telemetry.fault_line_count = analysis.fault_lines.size();
    for (const NodeSeismic& node : analysis.map.nodes) {
        telemetry.max_propagation_depth = std::max(telemetry.max_propagation_depth, node.result.propagation_depth);
        telemetry.max_propagation_breadth =
            std::max(telemetry.max_propagation_breadth, node.result.propagation_breadth);
        telemetry.max_amplification = std::max(telemetry.max_amplification, node.result.amplification);
        telemetry.max_intensity = std::max(telemetry.max_intensity, node.intensity);
    }
    return telemetry;
}

/* {
  "責務": "[TurnSeismicCache::analysis_for: 手の識別子と調整値が前回と同じなら保持している解析を返し、違えば解析を作り直す]",
  "処理": "[1: 識別子と調整値が前回と同じで解析があれば、それを返す] [2: 違えば analyze_seismic で新しい解析を作る] [3: 作成に成功した後で識別子・調整値・解析を置き換え、実行回数を1増やす]",
  "引数": "[turn_key: 手の識別子] [graph: 構造グラフ] [params: 調整値]",
  "戻り値": "[analysis: 保持している解析への参照]",
  "副作用": "[キャッシュの内容と実行回数を変更する]",
  "エラー": "[analyze_seismic と同じ。失敗した時はキャッシュを変更しない]",
  "補足": "[同じ手の中で候補ごとに呼んでも、解析は1回だけ作られる]"
} */
const SeismicAnalysis& TurnSeismicCache::analysis_for(std::uint64_t turn_key, const StructuralGraph& graph,
                                                      const SeismicParams& params) {
    if (analysis_ && key_ && *key_ == turn_key && params_ == params) {
        return *analysis_;
    }
    // 作成に失敗した時に古い内容を壊さないため、先に新しい解析を作る
    SeismicAnalysis analysis = analyze_seismic(graph, params);
    analysis_ = std::move(analysis);
    key_ = turn_key;
    params_ = params;
    ++compute_count_;
    return *analysis_;
}

/* {
  "責務": "[TurnSeismicCache::compute_count: これまでに解析を実行した回数を返す]",
  "処理": "[1: 実行回数を返す]",
  "引数": "[なし]",
  "戻り値": "[count: 実行回数]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::size_t TurnSeismicCache::compute_count() const noexcept {
    return compute_count_;
}

/* {
  "責務": "[TurnSeismicCache::clear: キャッシュの内容を捨て、次の analysis_for が必ず解析を作るようにする]",
  "処理": "[1: 手の識別子と解析を未設定にする] [2: 実行回数は保つ]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[キャッシュの内容を変更する]",
  "エラー": "[なし]"
} */
void TurnSeismicCache::clear() noexcept {
    key_.reset();
    analysis_.reset();
}

} // namespace kadoka::seismic
