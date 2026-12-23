/* {
  "責務": "[kadoka_seismic_radar_test: 震度レーダーの検証（入力検査・固定 ProbeSet・有界な伝播・SeismicMap の決定性・断層の上限・候補手の選択）]",
  "依存": "[kadoka_shogi_seismic_radar]"
} */

#include "kadoka/seismic_radar/seismic_radar.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using kadoka::seismic_radar::build_turn_context;
using kadoka::seismic_radar::CandidateSignal;
using kadoka::seismic_radar::choose_seismic_candidate;
using kadoka::seismic_radar::evaluate_candidate;
using kadoka::seismic_radar::fixed_probe_set;
using kadoka::seismic_radar::kMaxPropagationDepth;
using kadoka::seismic_radar::probe_magnitude;
using kadoka::seismic_radar::probe_node;
using kadoka::seismic_radar::ProbeKind;
using kadoka::seismic_radar::SeismicParams;
using kadoka::seismic_radar::SeismicResult;
using kadoka::seismic_radar::SeismicTelemetry;
using kadoka::seismic_radar::StructuralEdge;
using kadoka::seismic_radar::StructuralFeatureType;
using kadoka::seismic_radar::StructuralGraph;
using kadoka::seismic_radar::StructuralNode;
using kadoka::seismic_radar::TurnContext;
using kadoka::seismic_radar::validate_graph;
using kadoka::seismic_radar::validate_params;

int failures = 0;

// 失敗を数えて表示する検査。
// 引数: condition 真であるべき条件, message 失敗時の説明
void check(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}

// 近似比較（既定の許容誤差 1e-9）。
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

/* {
  "責務": "[make_graph: 固定の検査用の構造グラフを作る（節の安定度と、支えから依存への辺）]",
  "引数": "[stability: 節ごとの安定度] [edges: （支え, 依存, 伝達）の一覧]",
  "戻り値": "[graph: 構造グラフ]",
  "副作用": "[なし]"
} */
StructuralGraph make_graph(const std::vector<double>& stability,
                           const std::vector<std::tuple<std::uint32_t, std::uint32_t, double>>& edges) {
    StructuralGraph graph;
    for (std::size_t i = 0; i < stability.size(); ++i) {
        StructuralNode node;
        node.id = static_cast<std::uint32_t>(i);
        node.type = StructuralFeatureType::SquareControl;
        node.square = static_cast<std::uint8_t>(i);
        node.stability = stability[i];
        graph.nodes.push_back(node);
    }
    for (const auto& [support, dependent, coupling] : edges) {
        graph.edges.push_back(StructuralEdge{support, dependent, coupling});
    }
    return graph;
}

/* {
  "責務": "[adjacency_of: 辺から隣接表を作る（検査用。TurnContext と同じ形）]",
  "引数": "[graph: 構造グラフ]",
  "戻り値": "[adjacency: 支えの節ごとの（依存する節, 伝達）]",
  "副作用": "[なし]"
} */
std::vector<std::vector<std::pair<std::uint32_t, double>>> adjacency_of(const StructuralGraph& graph) {
    std::vector<std::vector<std::pair<std::uint32_t, double>>> adjacency(graph.nodes.size());
    for (const StructuralEdge& edge : graph.edges) {
        adjacency[edge.support].emplace_back(edge.dependent, edge.coupling);
    }
    return adjacency;
}

// 入力検査: 不正な節・辺・調整値が例外になり、正しい入力は通ること。
void test_validation() {
    const StructuralGraph good = make_graph({1.0, 0.5}, {{0, 1, 0.5}});
    bool threw = false;
    try {
        validate_graph(good);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(!threw, "valid graph must pass");

    StructuralGraph bad_id = good;
    bad_id.nodes[1].id = 5;
    threw = false;
    try {
        validate_graph(bad_id);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "node id must equal its index");

    StructuralGraph self_loop = make_graph({1.0}, {{0, 0, 0.5}});
    threw = false;
    try {
        validate_graph(self_loop);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "self loop must be rejected");

    StructuralGraph bad_stability = make_graph({1.5}, {});
    threw = false;
    try {
        validate_graph(bad_stability);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "stability above 1 must be rejected");

    SeismicParams params;
    threw = false;
    try {
        validate_params(params);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(!threw, "default params must pass validation");

    params.propagation_depth = kMaxPropagationDepth + 1;
    threw = false;
    try {
        validate_params(params);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "propagation depth above the cap must be rejected");

    params = SeismicParams{};
    params.root_top_n = 9;
    threw = false;
    try {
        validate_params(params);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "root_top_n above 8 must be rejected");
}

// 固定 ProbeSet は7件で、順序が固定されていること。
void test_fixed_probe_set() {
    const auto probes = fixed_probe_set();
    check(probes.size() == 7, "fixed probe set must have 7 probes");
    check(probes[0] == ProbeKind::ControlPressurePlus, "first probe must be control pressure +1");
    check(probes[6] == ProbeKind::MobilityReduction, "last probe must be mobility reduction");
    for (const ProbeKind kind : probes) {
        check(probe_magnitude(kind) > 0.0 && probe_magnitude(kind) <= 1.0, "probe magnitude must be in (0,1]");
    }
}

// 鎖（0→1→2→3、伝達1.0、安定度1.0）の伝播が深さの上限で止まること。
void test_chain_propagation() {
    const StructuralGraph graph = make_graph({1.0, 1.0, 1.0, 1.0}, {{0, 1, 1.0}, {1, 2, 1.0}, {2, 3, 1.0}});
    const auto adjacency = adjacency_of(graph);
    const std::vector<double> stability = {1.0, 1.0, 1.0, 1.0};
    const double magnitude = probe_magnitude(ProbeKind::ControlPressurePlus);

    SeismicTelemetry telemetry;
    const SeismicResult full =
        probe_node(graph, adjacency, stability, 0, ProbeKind::ControlPressurePlus, SeismicParams{}, telemetry);
    check(near(full.local_damage, magnitude), "local damage equals probe magnitude");
    check(near(full.propagated_damage, 3.0 * magnitude), "chain of 3 must carry the loss to every node");
    check(near(full.amplification, 3.0), "amplification is propagated / local");
    check(full.propagation_depth == 3, "propagation stops at depth 3");
    check(telemetry.max_propagation_depth == 3, "telemetry records depth 3");
    check(telemetry.probes_evaluated == 1, "one probe was evaluated");

    SeismicParams shallow;
    shallow.propagation_depth = 1;
    SeismicTelemetry telemetry_shallow;
    const SeismicResult limited =
        probe_node(graph, adjacency, stability, 0, ProbeKind::ControlPressurePlus, shallow, telemetry_shallow);
    check(near(limited.propagated_damage, magnitude), "depth 1 must reach only the next node");
    check(limited.propagation_depth == 1, "depth 1 result");
}

// 循環（0↔1）でも、深さの上限で有限に止まること。
void test_cycle_is_bounded() {
    const StructuralGraph graph = make_graph({1.0, 1.0}, {{0, 1, 1.0}, {1, 0, 1.0}});
    const auto adjacency = adjacency_of(graph);
    const std::vector<double> stability = {1.0, 1.0};
    const double magnitude = probe_magnitude(ProbeKind::ControlPressurePlus);
    SeismicTelemetry telemetry;
    const SeismicResult result =
        probe_node(graph, adjacency, stability, 0, ProbeKind::ControlPressurePlus, SeismicParams{}, telemetry);
    check(result.propagation_depth == 3, "cycle must stop at the depth cap");
    check(near(result.propagated_damage, 2.0 * magnitude), "cycle loss on node 1 over 2 transmissions");
}

// 節の損失は安定度を超えないこと。
void test_loss_capped_by_stability() {
    const StructuralGraph graph = make_graph({1.0, 0.1}, {{0, 1, 1.0}});
    const auto adjacency = adjacency_of(graph);
    const std::vector<double> stability = {1.0, 0.1};
    SeismicTelemetry telemetry;
    const SeismicResult result =
        probe_node(graph, adjacency, stability, 0, ProbeKind::ControlPressurePlus, SeismicParams{}, telemetry);
    check(near(result.propagated_damage, 0.1), "loss on node 1 is capped at its stability");
    check(result.collapsed_count >= 1, "node 1 is collapsed when its stability is used up");
}

// 同じ入力は同じ SeismicMap と FaultLine を返すこと（決定性）。重要地点は安定度の低い順に上限まで選ぶこと。
void test_map_deterministic_and_limited() {
    const StructuralGraph graph =
        make_graph({0.9, 0.2, 0.5, 0.1, 0.7}, {{0, 1, 0.9}, {1, 2, 0.9}, {2, 3, 0.9}, {3, 4, 0.9}});
    SeismicParams params;
    params.important_squares = 2;
    const TurnContext first = build_turn_context(graph, params);
    const TurnContext second = build_turn_context(graph, params);

    check(first.map.size() == 2, "important squares limit is applied");
    check(first.map.size() == second.map.size(), "map size is deterministic");
    for (std::size_t i = 0; i < first.map.size() && i < second.map.size(); ++i) {
        check(first.map[i].node == second.map[i].node, "map node order is deterministic");
        check(near(first.map[i].intensity, second.map[i].intensity), "map intensity is deterministic");
    }
    // 安定度の最小（節3: 0.1）が最初に選ばれる
    check(!first.map.empty() && first.map[0].node == 3, "lowest stability node is the first important square");
    for (const auto& entry : first.map) {
        check(entry.stability_reserve > 0.0 && entry.stability_reserve <= 1.0, "reserve in (0,1]");
        check(near(entry.stability_reserve, 1.0 / (1.0 + entry.intensity)), "reserve is 1 / (1 + intensity)");
    }
}

// 断層は有界（長さは深さの上限+1 以下）で、震源は震度の下限以上、出力数は上限以下であること。
void test_fault_lines_bounded() {
    const StructuralGraph graph =
        make_graph({0.2, 0.2, 0.2, 0.2, 0.2}, {{0, 1, 0.9}, {1, 2, 0.9}, {2, 3, 0.9}, {3, 4, 0.9}});
    SeismicParams params;
    params.important_squares = 5;
    params.max_fault_lines = 3;
    const TurnContext context = build_turn_context(graph, params);
    check(context.fault_lines.size() <= 3, "fault line count is capped");
    check(!context.fault_lines.empty(), "a strong chain yields fault lines");
    for (const auto& line : context.fault_lines) {
        check(line.node_ids.size() >= 2, "fault line has at least 2 nodes");
        check(line.node_ids.size() <= static_cast<std::size_t>(params.propagation_depth) + 1,
              "fault line length is bounded by depth");
        check(line.epicenter_intensity >= params.fault_intensity_threshold, "epicenter meets threshold");
    }
    for (std::size_t i = 1; i < context.fault_lines.size(); ++i) {
        check(context.fault_lines[i - 1].epicenter_intensity >= context.fault_lines[i].epicenter_intensity,
              "fault lines are sorted by epicenter intensity");
    }
}

// 断層探索の予算が尽きたら打ち切りを記録すること。
void test_fault_budget_exhausted() {
    const StructuralGraph graph = make_graph({0.2, 0.2, 0.2}, {{0, 1, 0.9}, {1, 2, 0.9}});
    SeismicParams params;
    params.fault_expansion_budget = 1;
    const TurnContext context = build_turn_context(graph, params);
    check(context.telemetry.budget_exhausted, "budget exhaustion is recorded");
    check(context.telemetry.fault_expansions <= 1, "expansions do not exceed the budget");
}

// 候補手の評価: 刺激の震度、補強の低下、SeismicScore の式、基本評価の下限を確かめる。
void test_candidate_scoring() {
    const StructuralGraph graph = make_graph({0.2, 0.9}, {{0, 1, 0.9}});
    SeismicParams params;
    TurnContext context = build_turn_context(graph, params);
    const double intensity0 = context.map.empty() ? -1.0 : context.map[0].intensity;

    CandidateSignal attack;
    attack.stimulated_nodes = {0};
    attack.base_value = 0.1;
    const auto score = evaluate_candidate(context, attack);
    check(near(score.attack_gain, intensity0), "attack gain equals the stimulated node intensity");
    check(near(score.score, params.alpha * score.attack_gain + params.gamma * 0.1),
          "SeismicScore = alpha * attack + beta * reinforcement + gamma * base");
    check(score.eligible, "base above the floor is eligible");

    CandidateSignal reinforce;
    reinforce.reinforced_nodes = {0};
    reinforce.base_value = 0.0;
    const auto reinforced = evaluate_candidate(context, reinforce);
    check(reinforced.reinforcement_gain >= 0.0, "reinforcement gain is not negative");

    CandidateSignal below;
    below.base_value = params.base_strength_floor - 0.1;
    below.stimulated_nodes = {0};
    check(!evaluate_candidate(context, below).eligible, "base below the floor is not eligible");

    CandidateSignal bad;
    bad.stimulated_nodes = {7};
    bool threw = false;
    try {
        evaluate_candidate(context, bad);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "out of range stimulated node must throw");
}

// 候補手の選択: 下限を満たし震度評価が最大のもの。root_top_n より後ろは評価しない。空や全滅は空の結果。
void test_choose_candidate() {
    const StructuralGraph graph = make_graph({0.2, 0.9}, {{0, 1, 0.9}});
    SeismicParams params;
    TurnContext context = build_turn_context(graph, params);

    CandidateSignal ineligible;
    ineligible.base_value = -0.9;
    ineligible.stimulated_nodes = {0};
    CandidateSignal quiet;
    quiet.base_value = 0.1;
    CandidateSignal attack;
    attack.base_value = 0.1;
    attack.stimulated_nodes = {0};
    const std::vector<CandidateSignal> candidates = {ineligible, quiet, attack};

    const auto chosen = choose_seismic_candidate(context, candidates);
    check(chosen.has_value() && *chosen == 2, "the attacking eligible candidate is chosen");

    TurnContext limited = build_turn_context(graph, params);
    limited.params.root_top_n = 1;
    check(!choose_seismic_candidate(limited, candidates).has_value(),
          "root_top_n limits evaluation to the first (ineligible) candidate");

    const std::vector<CandidateSignal> none;
    check(!choose_seismic_candidate(context, none).has_value(), "empty candidates give no choice");

    const std::vector<CandidateSignal> only_ineligible = {ineligible};
    check(!choose_seismic_candidate(context, only_ineligible).has_value(), "all ineligible candidates give no choice");
}

} // namespace

int main() {
    test_validation();
    test_fixed_probe_set();
    test_chain_propagation();
    test_cycle_is_bounded();
    test_loss_capped_by_stability();
    test_map_deterministic_and_limited();
    test_fault_lines_bounded();
    test_fault_budget_exhausted();
    test_candidate_scoring();
    test_choose_candidate();
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "kadoka_seismic_radar_test: all checks passed\n";
    return 0;
}
