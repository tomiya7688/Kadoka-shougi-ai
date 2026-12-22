#include "kadoka/seismic/seismic_radar.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::seismic::CandidateEffect;
using kadoka::seismic::FaultLine;
using kadoka::seismic::NodeId;
using kadoka::seismic::Probe;
using kadoka::seismic::ProbeKind;
using kadoka::seismic::SeismicConfig;
using kadoka::seismic::StabilityChange;
using kadoka::seismic::StructuralEdge;
using kadoka::seismic::StructuralFeatureType;
using kadoka::seismic::StructuralGraph;
using kadoka::seismic::StructuralNode;

// {
//   責務: [require: 回帰条件を Release でも評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの実数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較する値] [rhs: 比較する値] [tolerance: 許容誤差],
//   戻り値: [equal: 許容誤差内なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs, const double tolerance = 1e-9) {
    return std::fabs(lhs - rhs) <= tolerance;
}

// {
//   責務: [make_node: 指定の安定度を持つ構造ノードを作る],
//   処理: [1: id・升・安定度・重要度を設定する],
//   引数: [id: ノード id] [stability: 安定度] [importance: 重要度] [own: 自陣なら true],
//   戻り値: [node: 作ったノード],
//   副作用: [なし],
//   エラー: [なし]
// }
StructuralNode make_node(const NodeId id, const double stability, const double importance = 1.0,
                         const bool own = true) {
    StructuralNode node;
    node.id = id;
    node.type = StructuralFeatureType::Defender;
    node.square = static_cast<std::uint8_t>(id % 81);
    node.own = own;
    node.stability = stability;
    node.importance = importance;
    return node;
}

// {
//   責務: [make_edge: 支えから依存先への依存辺を作る],
//   処理: [1: 端点と伝わりやすさを設定する],
//   引数: [support: 支えのノード] [dependent: 依存先のノード] [coupling: 伝わりやすさ],
//   戻り値: [edge: 作った辺],
//   副作用: [なし],
//   エラー: [なし]
// }
StructuralEdge make_edge(const NodeId support, const NodeId dependent, const double coupling) {
    StructuralEdge edge;
    edge.support = support;
    edge.dependent = dependent;
    edge.coupling = coupling;
    return edge;
}

// {
//   責務: [chain_graph: 安定度 0 のノードを一列に並べた依存鎖（A -> B -> C）を作る],
//   処理: [1: 長さ分のノードを作る] [2: 隣り合うノードを coupling 1 で結ぶ],
//   引数: [length: ノード数],
//   戻り値: [graph: 作った鎖],
//   副作用: [なし],
//   エラー: [なし]
// }
StructuralGraph chain_graph(const std::size_t length) {
    StructuralGraph graph;
    for (std::size_t i = 0; i < length; ++i)
        graph.nodes.push_back(make_node(static_cast<NodeId>(i + 1), 0.0, 1.0 - 0.1 * static_cast<double>(i)));
    for (std::size_t i = 0; i + 1 < length; ++i)
        graph.edges.push_back(make_edge(static_cast<NodeId>(i + 1), static_cast<NodeId>(i + 2), 1.0));
    return graph;
}

// {
//   責務: [expect_throw: 処理が invalid_argument を送出することを確かめる],
//   処理: [1: 処理を実行する] [2: invalid_argument なら成功とする] [3: 送出されなければ失敗とする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [送出されなければ runtime_error]
// }
void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [test_fixed_probe_set: 固定 probe 集合が4件で、強さが (0, 1] かつ毎回同じ順序かを確かめる],
//   処理: [1: 2回取得する] [2: 件数と強さの範囲を確かめる] [3: 2回の結果が一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_fixed_probe_set() {
    const std::vector<Probe> first = kadoka::seismic::fixed_probe_set();
    const std::vector<Probe> second = kadoka::seismic::fixed_probe_set();
    require(first.size() == 4, "固定 probe は4件である必要があります");
    for (const Probe& probe : first)
        require(probe.strength > 0.0 && probe.strength <= 1.0, "probe の強さは (0, 1] である必要があります");
    require(first.size() == second.size(), "固定 probe の件数が毎回同じである必要があります");
    for (std::size_t i = 0; i < first.size(); ++i)
        require(first[i].kind == second[i].kind && first[i].strength == second[i].strength,
                "固定 probe の順序が毎回同じである必要があります");
}

// {
//   責務: [test_chain_propagation: 依存鎖で損傷が段階的に伝わり、増幅率と経路が手計算と一致するかを確かめる],
//   処理: [1: 3ノードの鎖の起点へ強さ 1 の probe を加える] [2: 損傷・増幅率・深さ・経路を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_chain_propagation() {
    const StructuralGraph graph = chain_graph(3);
    SeismicConfig config;
    const Probe probe{ProbeKind::DefenderRemoval, 1.0};
    const auto result = kadoka::seismic::probe_node(graph, 1, probe, config);
    require(near(result.local_damage, 1.0), "局所損傷は 強さ * (1 - 安定度) = 1 である必要があります");
    require(near(result.propagated_damage, 2.0), "伝播損傷は B と C で合計 2 である必要があります");
    require(near(result.amplification, 2.0), "増幅率は 伝播 / 局所 = 2 である必要があります");
    require(result.propagation_depth == 2, "最大伝播深さは 2 である必要があります");
    require(result.visited_nodes == 3, "訪問ノード数は 3 である必要があります");
    require(!result.depth_limit_reached, "鎖の終端まで届くため上限では止まらないはずです");
    require(result.path == std::vector<NodeId>({1, 2, 3}), "経路は起点から終点の順である必要があります");
}

// {
//   責務: [test_depth_limit: 伝播が深さの上限で止まり、上限で止まったことが記録されるかを確かめる],
//   処理: [1: 5ノードの鎖を深さ 1 と 2 で伝播させる] [2: 届く深さと上限フラグを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_depth_limit() {
    const StructuralGraph graph = chain_graph(5);
    const Probe probe{ProbeKind::ControlPressure, 1.0};
    SeismicConfig shallow;
    shallow.propagation_depth = 1;
    const auto one = kadoka::seismic::probe_node(graph, 1, probe, shallow);
    require(one.propagation_depth == 1 && one.visited_nodes == 2, "深さ 1 では B までしか届かないはずです");
    require(one.depth_limit_reached, "深さ 1 で次の層が残るため上限フラグが立つはずです");

    SeismicConfig two;
    two.propagation_depth = 2;
    const auto two_result = kadoka::seismic::probe_node(graph, 1, probe, two);
    require(two_result.propagation_depth == 2 && two_result.visited_nodes == 3, "深さ 2 では C までが上限です");
    require(two_result.depth_limit_reached, "深さ 2 でも D が残るため上限フラグが立つはずです");
}

// {
//   責務: [test_cycle_terminates: 循環する依存があっても伝播が有限に止まり、各ノードを1回だけ訪問するかを確かめる],
//   処理: [1: A と B が互いを支える循環を作る] [2: 深さ 3 で伝播させる] [3: 訪問数と損傷を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_cycle_terminates() {
    StructuralGraph graph;
    graph.nodes = {make_node(1, 0.0), make_node(2, 0.0)};
    graph.edges = {make_edge(1, 2, 1.0), make_edge(2, 1, 1.0)};
    const auto result = kadoka::seismic::probe_node(graph, 1, Probe{ProbeKind::LineOpen, 1.0}, SeismicConfig{});
    require(result.visited_nodes == 2, "循環では各ノードを1回だけ訪問するはずです");
    require(near(result.propagated_damage, 1.0), "循環を戻った分の損傷は加えないはずです");
    require(!result.depth_limit_reached, "循環では次の層が残らないため上限で止まらないはずです");
}

// {
//   責務: [test_stable_origin: 安定度 1 の地点は揺れても損傷せず、増幅率が 0 になるかを確かめる],
//   処理: [1: 安定度 1 のノードへ probe を加える] [2: 損傷・増幅率・経路を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_stable_origin() {
    StructuralGraph graph;
    graph.nodes = {make_node(1, 1.0), make_node(2, 0.0)};
    graph.edges = {make_edge(1, 2, 1.0)};
    const auto result = kadoka::seismic::probe_node(graph, 1, Probe{ProbeKind::DefenderRemoval, 1.0}, SeismicConfig{});
    require(near(result.local_damage, 0.0), "安定度 1 の局所損傷は 0 である必要があります");
    require(near(result.propagated_damage, 0.0), "局所損傷が 0 なら伝播しないはずです");
    require(near(result.amplification, 0.0), "局所損傷が 0 のとき増幅率は 0 である必要があります");
    require(result.path == std::vector<NodeId>({1}), "伝播しない時の経路は起点だけのはずです");
}

// {
//   責務: [test_single_node_intensity: 依存の無い1地点の震度が probe 平均の局所損傷に一致するかを確かめる],
//   処理: [1: 安定度 0.5 の1ノードを解析する] [2: 震度 = 平均強さ * 0.5 と一致するかを確かめる] [3: 増幅率・深さ・予備の値を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_single_node_intensity() {
    StructuralGraph graph;
    graph.nodes = {make_node(7, 0.5)};
    const auto analysis = kadoka::seismic::analyze(graph, SeismicConfig{});
    require(analysis.map.size() == 1, "地点は1件のはずです");
    // 固定 probe の強さ 0.5, 1.0, 0.75, 0.25 の平均は 0.625。安定度 0.5 で半分になる
    require(near(analysis.map[0].intensity, 0.3125), "震度は 平均強さ * (1 - 安定度) = 0.3125 である必要があります");
    require(near(analysis.map[0].amplification, 0.0), "伝播が無いので増幅率は 0 のはずです");
    require(analysis.map[0].propagation_depth == 0, "伝播が無いので深さは 0 のはずです");
    require(near(analysis.map[0].stability_reserve, 0.6875), "安定度の予備は 1 - 震度 のはずです");
}

// {
//   責務: [test_fault_line_and_determinism: 断層線が抽出され、同じ入力から同じ結果が出るかを確かめる],
//   処理: [1: 3ノードの鎖を2回解析する] [2: 断層線 [1,2,3] の強さ 2.0 を確かめる] [3: 2回の結果が一致することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_fault_line_and_determinism() {
    const StructuralGraph graph = chain_graph(3);
    const SeismicConfig config;
    const auto first = kadoka::seismic::analyze(graph, config);
    const auto second = kadoka::seismic::analyze(graph, config);
    require(!first.fault_lines.empty(), "鎖には断層線が1つ以上あるはずです");
    const FaultLine& top = first.fault_lines.front();
    require(top.path == std::vector<NodeId>({1, 2, 3}), "最も強い断層線は [1,2,3] のはずです");
    require(near(top.strength, 2.0), "断層線の強さは最大 probe の総伝播量 2.0 のはずです");

    require(first.map.size() == second.map.size(), "決定性: 地点数が一致する必要があります");
    for (std::size_t i = 0; i < first.map.size(); ++i)
        require(first.map[i].intensity == second.map[i].intensity && first.map[i].node == second.map[i].node,
                "決定性: 同じ入力から同じ震度が出る必要があります");
    require(first.fault_lines.size() == second.fault_lines.size(), "決定性: 断層線の数が一致する必要があります");
}

// {
//   責務: [test_telemetry_and_important_limit: テレメトリの値と重要地点の上限が仕様どおりかを確かめる],
//   処理: [1: 3ノードの鎖を深さ 3 で解析する] [2: probe 数・最大深さ・上限フラグを確かめる] [3: 重要地点を1件に制限する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_telemetry_and_important_limit() {
    const StructuralGraph graph = chain_graph(3);
    const auto analysis = kadoka::seismic::analyze(graph, SeismicConfig{});
    require(analysis.telemetry.probes_applied == 12, "3地点 * 4 probe = 12 回のはずです");
    require(analysis.telemetry.max_propagation_depth == 2, "最大伝播深さは 2 のはずです");
    require(!analysis.telemetry.depth_limit_reached, "鎖の終端まで届く設定では上限フラグは立たないはずです");

    SeismicConfig limited;
    limited.important_squares = 1;
    const auto one = kadoka::seismic::analyze(graph, limited);
    require(one.map.size() == 1 && one.map[0].node == 1, "重要度が最大の地点 1 だけを解析するはずです");
}

// {
//   責務: [test_candidate_selection: 攻撃利得・補強利得・震源・強さの床・同点の扱いを確かめる],
//   処理: [1: 自陣 O と敵 E の2ノードを解析する] [2: 敵を崩す候補と自陣を補強する候補を評価する] [3: 強さの床と同点の扱いを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_candidate_selection() {
    StructuralGraph graph;
    graph.nodes = {make_node(1, 0.5, 1.0, true), make_node(2, 0.5, 1.0, false)};
    SeismicConfig config;
    const auto analysis = kadoka::seismic::analyze(graph, config);

    const CandidateEffect attack{"敵を崩す", 0.0, {StabilityChange{2, -0.5}}};
    const CandidateEffect reinforce{"自陣を補強", 0.0, {StabilityChange{1, 0.5}}};
    const CandidateEffect quiet{"静かな手", 1.0, {}};

    const auto selection =
        kadoka::seismic::select_seismic_candidate(graph, analysis, {attack, reinforce, quiet}, config);
    require(selection.scores.size() == 3, "候補ごとの評価は入力と同じ件数のはずです");
    require(near(selection.scores[0].attack_gain, 0.3125), "敵を崩す候補の攻撃利得は 0.3125 のはずです");
    require(selection.scores[0].epicenter.has_value() && *selection.scores[0].epicenter == 2,
            "震源は崩れた敵ノード 2 のはずです");
    require(near(selection.scores[1].reinforcement_gain, 0.3125), "補強候補の補強利得は 0.3125 のはずです");
    require(selection.scores[1].attack_gain == 0.0, "自陣だけを変える候補は攻撃利得を持たないはずです");

    // 既定の強さの床 0 では、基本価値 1 の静かな手が SeismicScore 最大（1.0 > 0.3125）
    require(selection.chosen.has_value() && *selection.chosen == 2, "SeismicScore 最大の候補 2 を選ぶはずです");

    // 強さの床を 0.5 にすると、基本価値 0 の2候補は選ばれない
    SeismicConfig floored = config;
    floored.strength_floor = 0.5;
    const auto floor_selection =
        kadoka::seismic::select_seismic_candidate(graph, analysis, {attack, reinforce, quiet}, floored);
    require(!floor_selection.scores[0].eligible && !floor_selection.scores[1].eligible,
            "強さの床未満の候補は選ばれないはずです");
    require(floor_selection.chosen.has_value() && *floor_selection.chosen == 2, "床を満たす候補 2 を選ぶはずです");

    // 床を満たす候補が無ければ nullopt
    SeismicConfig none = config;
    none.strength_floor = 2.0;
    const auto none_selection = kadoka::seismic::select_seismic_candidate(graph, analysis, {attack, reinforce}, none);
    require(!none_selection.chosen.has_value(), "床を満たす候補が無ければ選ばないはずです");

    // 同点（同じ攻撃利得と補強利得）は入力順で先の候補
    const CandidateEffect first_tie{"同点A", 0.0, {StabilityChange{2, -0.5}}};
    const CandidateEffect second_tie{"同点B", 0.0, {StabilityChange{2, -0.5}}};
    const auto tie = kadoka::seismic::select_seismic_candidate(graph, analysis, {first_tie, second_tie}, config);
    require(tie.chosen.has_value() && *tie.chosen == 0, "同点は入力順で先の候補を選ぶはずです");

    // 候補が無ければ nullopt
    const auto empty = kadoka::seismic::select_seismic_candidate(graph, analysis, {}, config);
    require(!empty.chosen.has_value() && empty.scores.empty(), "候補が無ければ選ばないはずです");
}

// {
//   責務: [test_root_top_n: 基本価値の上位 root_top_n 件だけを震度で測ることを確かめる],
//   処理: [1: root_top_n を 1 にする] [2: 基本価値の低い候補は評価されないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void test_root_top_n() {
    StructuralGraph graph;
    graph.nodes = {make_node(1, 0.5, 1.0, true), make_node(2, 0.5, 1.0, false)};
    SeismicConfig config;
    config.root_top_n = 1;
    const auto analysis = kadoka::seismic::analyze(graph, config);
    const CandidateEffect low{"低い基本価値", 0.0, {StabilityChange{2, -0.5}}};
    const CandidateEffect high{"高い基本価値", 2.0, {}};
    const auto selection = kadoka::seismic::select_seismic_candidate(graph, analysis, {low, high}, config);
    require(!selection.scores[0].evaluated, "上位 1 件の外の候補は評価しないはずです");
    require(selection.scores[1].evaluated, "基本価値が最も高い候補は評価するはずです");
    require(selection.chosen.has_value() && *selection.chosen == 1, "評価された候補 1 を選ぶはずです");
}

// {
//   責務: [test_validation: 不正な入力・設定・候補を invalid_argument で拒否することを確かめる],
//   処理: [1: グラフの不正（範囲外・重複・未知の id・自己ループ・非有限）を拒否する] [2: 設定の不正を拒否する] [3: 候補の不正を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_validation() {
    const SeismicConfig config;
    StructuralGraph out_of_range;
    out_of_range.nodes = {make_node(1, 1.5)};
    expect_throw([&] { kadoka::seismic::analyze(out_of_range, config); }, "安定度の範囲外を拒否するはずです");

    StructuralGraph duplicate;
    duplicate.nodes = {make_node(1, 0.5), make_node(1, 0.5)};
    expect_throw([&] { kadoka::seismic::analyze(duplicate, config); }, "重複 id を拒否するはずです");

    StructuralGraph unknown_edge;
    unknown_edge.nodes = {make_node(1, 0.5)};
    unknown_edge.edges = {make_edge(1, 9, 0.5)};
    expect_throw([&] { kadoka::seismic::analyze(unknown_edge, config); }, "未知の辺の端点を拒否するはずです");

    StructuralGraph self_loop;
    self_loop.nodes = {make_node(1, 0.5)};
    self_loop.edges = {make_edge(1, 1, 0.5)};
    expect_throw([&] { kadoka::seismic::analyze(self_loop, config); }, "自己ループを拒否するはずです");

    StructuralGraph nan_coupling;
    nan_coupling.nodes = {make_node(1, 0.5), make_node(2, 0.5)};
    nan_coupling.edges = {make_edge(1, 2, std::nan(""))};
    expect_throw([&] { kadoka::seismic::analyze(nan_coupling, config); }, "非有限の伝わりやすさを拒否するはずです");

    const StructuralGraph chain = chain_graph(2);
    SeismicConfig zero_probes;
    zero_probes.probes_per_square = 0;
    expect_throw([&] { kadoka::seismic::analyze(chain, zero_probes); }, "probe 数 0 を拒否するはずです");

    SeismicConfig too_deep;
    too_deep.propagation_depth = 4;
    expect_throw([&] { kadoka::seismic::analyze(chain, too_deep); }, "深さ 4 を拒否するはずです");

    const auto analysis = kadoka::seismic::analyze(chain, config);
    expect_throw(
        [&] {
            kadoka::seismic::select_seismic_candidate(
                chain, analysis, {CandidateEffect{"未知", 0.0, {StabilityChange{9, 0.1}}}}, config);
        },
        "未知の候補ノードを拒否するはずです");
    expect_throw(
        [&] {
            kadoka::seismic::select_seismic_candidate(
                chain, analysis, {CandidateEffect{"過大", 0.0, {StabilityChange{1, 2.0}}}}, config);
        },
        "範囲外の変化量を拒否するはずです");
    expect_throw([&] { kadoka::seismic::probe_node(chain, 9, Probe{ProbeKind::LineOpen, 1.0}, config); },
                 "未知の起点を拒否するはずです");
    expect_throw([&] { kadoka::seismic::probe_node(chain, 1, Probe{ProbeKind::LineOpen, 0.0}, config); },
                 "強さ 0 の probe を拒否するはずです");
}

} // namespace

// {
//   責務: [main: 震度レーダー v0 の試験を順に実行し、失敗があれば終了コードを返す],
//   処理: [1: 各試験を実行する] [2: 失敗があれば理由を表示して 1 を返す] [3: すべて通れば 0 を返す],
//   引数: [なし],
//   戻り値: [exit_code: 0 は成功、1 は失敗],
//   副作用: [失敗理由を標準エラーへ出力する],
//   エラー: [各試験の失敗は捕捉して報告する]
// }
int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"fixed_probe_set", test_fixed_probe_set},
        {"chain_propagation", test_chain_propagation},
        {"depth_limit", test_depth_limit},
        {"cycle_terminates", test_cycle_terminates},
        {"stable_origin", test_stable_origin},
        {"single_node_intensity", test_single_node_intensity},
        {"fault_line_and_determinism", test_fault_line_and_determinism},
        {"telemetry_and_important_limit", test_telemetry_and_important_limit},
        {"candidate_selection", test_candidate_selection},
        {"root_top_n", test_root_top_n},
        {"validation", test_validation},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "ok: " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "失敗: " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
