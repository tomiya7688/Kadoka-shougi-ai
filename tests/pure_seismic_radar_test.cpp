#include "kadoka/pure_seismic/seismic_radar.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pure_seismic::ExtractFaultLines;
using kadoka::pure_seismic::FaultLine;
using kadoka::pure_seismic::kMaxImportantSquares;
using kadoka::pure_seismic::kMaxProbesPerSquare;
using kadoka::pure_seismic::kMaxRootTopN;
using kadoka::pure_seismic::ProbeKind;
using kadoka::pure_seismic::ProbeSample;
using kadoka::pure_seismic::PropagateShock;
using kadoka::pure_seismic::SquareProbeSample;
using kadoka::pure_seismic::SquareSeismic;
using kadoka::pure_seismic::StructuralEdge;
using kadoka::pure_seismic::StructuralFeatureType;
using kadoka::pure_seismic::StructuralGraph;
using kadoka::pure_seismic::StructuralNode;

/* {
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する（Release でも評価する）" },
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "near": "2つの実数が許容誤差内で等しいかを判定する" },
  "引数": { "a": "値1", "b": "値2" },
  "戻り値": { "ok": "差が 1e-9 以下なら true" }
}
*/
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": { "expect_throw": "処理が std::invalid_argument を送出することを確認する" },
  "引数": { "action": "実行する処理", "message": "失敗時の理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "例外が送出されなかったとき" }
}
*/
void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": { "make_node": "テスト用の構造ノードを作る" },
  "引数": { "square": "升の番号", "stability": "地盤の強さ" },
  "戻り値": { "node": "作った構造ノード" }
}
*/
StructuralNode make_node(std::size_t square, double stability) {
    StructuralNode node;
    node.type = StructuralFeatureType::SquareControl;
    node.square = square;
    node.stability = stability;
    return node;
}

/* {
  "責務": { "make_chain": "ノードを一直線に支えるグラフ（0 -> 1 -> ... -> n-1）を作る" },
  "引数": { "count": "ノード数", "coupling": "各辺の伝達係数", "stability": "各ノードの地盤の強さ" },
  "戻り値": { "graph": "作った構造グラフ" }
}
*/
StructuralGraph make_chain(std::size_t count, double coupling, double stability) {
    StructuralGraph graph;
    for (std::size_t i = 0; i < count; ++i) {
        graph.nodes.push_back(make_node(i, stability));
    }
    for (std::size_t i = 0; i + 1 < count; ++i) {
        graph.edges.push_back(StructuralEdge{i, i + 1, coupling});
    }
    return graph;
}

/* {
  "責務": { "make_square": "テスト用の震度の地点を作る" },
  "引数": { "node": "ノードの添字", "intensity": "震度" },
  "戻り値": { "square": "作った震度の地点" }
}
*/
SquareSeismic make_square(std::size_t node, double intensity) {
    SquareSeismic square;
    square.node = node;
    square.intensity = intensity;
    return square;
}

/* {
  "責務": { "test_rejects_invalid_graph": "stability・添字・自己辺・coupling の不正を拒否することを検証する" }
}
*/
void test_rejects_invalid_graph() {
    StructuralGraph bad_stability = make_chain(2, 1.0, 1.5);
    expect_throw([&] { PropagateShock(bad_stability, 0, 1.0); }, "stability > 1 を拒否する必要があります");

    StructuralGraph out_of_range = make_chain(2, 1.0, 0.0);
    out_of_range.edges.push_back(StructuralEdge{0, 5, 1.0});
    expect_throw([&] { PropagateShock(out_of_range, 0, 1.0); }, "範囲外の辺を拒否する必要があります");

    StructuralGraph self_edge = make_chain(2, 1.0, 0.0);
    self_edge.edges.push_back(StructuralEdge{1, 1, 1.0});
    expect_throw([&] { PropagateShock(self_edge, 0, 1.0); }, "自己辺を拒否する必要があります");

    StructuralGraph negative_coupling = make_chain(2, -1.0, 0.0);
    expect_throw([&] { PropagateShock(negative_coupling, 0, 1.0); }, "負の coupling を拒否する必要があります");
}

/* {
  "責務": { "test_chain_propagation_is_bounded": "連鎖の伝播が段数上限で止まり、増幅率と広がりが正しいことを検証する" }
}
*/
void test_chain_propagation_is_bounded() {
    /* 係数2の一直線。局所1 -> 段1で2、段2で4、段3で8 */
    const StructuralGraph chain = make_chain(4, 2.0, 0.0);

    const auto full = PropagateShock(chain, 0, 1.0, 3);
    require(near(full.propagated_damage, 14.0), "段数3の伝播量は14のはずです");
    require(near(full.amplification, 15.0), "増幅率は15のはずです");
    require(full.propagation_depth == 3, "伝播の深さは3のはずです");
    require(full.propagation_breadth == 3, "伝播の広がりは3のはずです");

    /* 段数1では1段先までしか届かない */
    const auto shallow = PropagateShock(chain, 0, 1.0, 1);
    require(near(shallow.propagated_damage, 2.0), "段数1の伝播量は2のはずです");
    require(shallow.propagation_depth == 1, "段数1の伝播の深さは1のはずです");

    /* 段数0では伝播しない */
    const auto none = PropagateShock(chain, 0, 1.0, 0);
    require(near(none.propagated_damage, 0.0), "段数0では伝播しないはずです");
    require(near(none.amplification, 1.0), "段数0の増幅率は1のはずです");

    /* 段数上限を超えると拒否する */
    expect_throw([&] { PropagateShock(chain, 0, 1.0, 4); }, "段数上限を超える指定を拒否する必要があります");
}

/* {
  "責務": { "test_stability_blocks_transmission": "地盤が完全に強い地点（stability 1）では揺れが伝わらないことを検証する" }
}
*/
void test_stability_blocks_transmission() {
    StructuralGraph graph = make_chain(3, 1.0, 0.0);
    graph.nodes[1].stability = 1.0;
    const auto result = PropagateShock(graph, 0, 1.0, 3);
    require(near(result.propagated_damage, 0.0), "stability 1 の地点へは伝わらないはずです");
    require(result.propagation_breadth == 0, "伝播の広がりは0のはずです");
}

/* {
  "責務": { "test_cycle_terminates": "循環する依存辺でも各地点が1回だけ受け、有界に止まることを検証する" }
}
*/
void test_cycle_terminates() {
    StructuralGraph graph = make_chain(2, 1.0, 0.0);
    graph.edges.push_back(StructuralEdge{1, 0, 1.0});
    const auto result = PropagateShock(graph, 0, 1.0, 3);
    require(near(result.propagated_damage, 1.0), "循環しても伝播量は1のはずです");
    require(result.propagation_breadth == 1, "伝播の広がりは1のはずです");
}

/* {
  "責務": { "test_map_is_probe_mean": "震度が probe の平均、StabilityReserve が 1/(1+震度) になることを検証する" }
}
*/
void test_map_is_probe_mean() {
    const StructuralGraph graph = make_chain(1, 0.0, 0.0);
    SquareProbeSample sample;
    sample.node = 0;
    sample.probes = {ProbeSample{ProbeKind::ControlPressurePlus, 1.0}, ProbeSample{ProbeKind::MobilityReduction, 3.0}};
    const auto map = kadoka::pure_seismic::BuildSeismicMap(graph, {sample}, 3);
    require(map.size() == 1, "地点は1つのはずです");
    require(near(map[0].intensity, 2.0), "震度は probe の平均2のはずです");
    require(near(map[0].amplification, 1.0), "伝播なしの増幅率は1のはずです");
    require(near(map[0].stability_reserve, 1.0 / 3.0), "StabilityReserve は 1/3 のはずです");
}

/* {
  "責務": { "test_probe_set_is_validated": "probe の個数超過・固定順違反・負の値・重複地点・個数超過を拒否することを検証する" }
}
*/
void test_probe_set_is_validated() {
    const StructuralGraph graph = make_chain(3, 1.0, 0.0);

    SquareProbeSample too_many;
    too_many.node = 0;
    for (std::size_t i = 0; i <= kMaxProbesPerSquare; ++i) {
        too_many.probes.push_back(ProbeSample{ProbeKind::ControlPressurePlus, 1.0});
    }
    expect_throw([&] { kadoka::pure_seismic::BuildSeismicMap(graph, {too_many}, 1); },
                 "probe の個数超過を拒否する必要があります");

    SquareProbeSample unordered;
    unordered.node = 0;
    unordered.probes = {ProbeSample{ProbeKind::MobilityReduction, 1.0},
                        ProbeSample{ProbeKind::ControlPressurePlus, 1.0}};
    expect_throw([&] { kadoka::pure_seismic::BuildSeismicMap(graph, {unordered}, 1); },
                 "固定順違反を拒否する必要があります");

    SquareProbeSample negative;
    negative.node = 0;
    negative.probes = {ProbeSample{ProbeKind::DefenderRemoval, -1.0}};
    expect_throw([&] { kadoka::pure_seismic::BuildSeismicMap(graph, {negative}, 1); },
                 "負の局所ダメージを拒否する必要があります");

    SquareProbeSample first;
    first.node = 1;
    first.probes = {ProbeSample{ProbeKind::DefenderRemoval, 1.0}};
    expect_throw([&] { kadoka::pure_seismic::BuildSeismicMap(graph, {first, first}, 1); },
                 "同じ地点の重複を拒否する必要があります");

    std::vector<SquareProbeSample> too_many_squares(kMaxImportantSquares + 1, first);
    expect_throw([&] { kadoka::pure_seismic::BuildSeismicMap(graph, too_many_squares, 1); },
                 "重要地点の個数超過を拒否する必要があります");
}

/* {
  "責務": { "test_map_is_sorted_and_deterministic": "地点の入力順によらず昇順に並び、同じ入力で同じ結果になることを検証する" }
}
*/
void test_map_is_sorted_and_deterministic() {
    const StructuralGraph graph = make_chain(3, 1.5, 0.2);
    SquareProbeSample a;
    a.node = 2;
    a.probes = {ProbeSample{ProbeKind::LineOpenClose, 1.0}};
    SquareProbeSample b;
    b.node = 0;
    b.probes = {ProbeSample{ProbeKind::KeySquareOccupation, 2.0}};

    const auto first = kadoka::pure_seismic::BuildSeismicMap(graph, {a, b}, 3);
    const auto second = kadoka::pure_seismic::BuildSeismicMap(graph, {b, a}, 3);
    require(first.size() == 2 && first[0].node == 0 && first[1].node == 2, "出力は地点の昇順のはずです");
    require(first.size() == second.size(), "同じ入力の結果の大きさが一致するはずです");
    for (std::size_t i = 0; i < first.size(); ++i) {
        require(first[i].node == second[i].node && near(first[i].intensity, second[i].intensity),
                "同じ入力では同じ震度になるはずです");
    }
}

/* {
  "責務": { "test_epicenter": "震源が最大震度の地点で、同点は添字の小さい地点になることを検証する" }
}
*/
void test_epicenter() {
    require(!kadoka::pure_seismic::FindEpicenter({}).has_value(), "空の一覧には震源がないはずです");

    const std::vector<SquareSeismic> map = {make_square(4, 2.0), make_square(1, 3.0), make_square(2, 3.0)};
    const std::optional<std::size_t> epicenter = kadoka::pure_seismic::FindEpicenter(map);
    require(epicenter.has_value() && *epicenter == 1, "同点は添字の小さい1が震源のはずです");
}

/* {
  "責務": { "test_fault_line_follows_hot_chain": "高脆弱地点が依存辺で連なる経路だけが断層になることを検証する" }
}
*/
void test_fault_line_follows_hot_chain() {
    const StructuralGraph graph = make_chain(3, 1.0, 0.0);
    const std::vector<SquareSeismic> hot = {make_square(0, 5.0), make_square(1, 5.0), make_square(2, 5.0)};
    const std::vector<FaultLine> lines = ExtractFaultLines(graph, hot, 1.0, 3);
    require(lines.size() == 1, "断層は1本のはずです");
    require(lines[0].nodes == std::vector<std::size_t>({0, 1, 2}), "断層は 0 -> 1 -> 2 のはずです");

    /* 中央が閾値未満なら連続しない */
    const std::vector<SquareSeismic> broken = {make_square(0, 5.0), make_square(1, 0.5), make_square(2, 5.0)};
    require(ExtractFaultLines(graph, broken, 1.0, 3).empty(), "連続しない地点からは断層が出ないはずです");
}

/* {
  "責務": { "test_fault_line_is_bounded": "断層の長さが段数上限に従い、深さ0では断層が出ないことを検証する" }
}
*/
void test_fault_line_is_bounded() {
    const StructuralGraph graph = make_chain(6, 1.0, 0.0);
    std::vector<SquareSeismic> hot;
    for (std::size_t i = 0; i < 6; ++i) {
        hot.push_back(make_square(i, 5.0));
    }
    const std::vector<FaultLine> lines = ExtractFaultLines(graph, hot, 1.0, 3);
    bool found_bounded_line = false;
    for (const FaultLine& line : lines) {
        require(line.nodes.size() <= 4, "段数3の断層は4ノード以下のはずです");
        if (line.nodes == std::vector<std::size_t>({0, 1, 2, 3})) {
            found_bounded_line = true;
        }
    }
    require(found_bounded_line, "0 -> 1 -> 2 -> 3 の断層があるはずです");
    require(ExtractFaultLines(graph, hot, 1.0, 0).empty(), "段数0では断層は出ないはずです");
}

/* {
  "責務": { "test_score_and_root_selection": "SeismicScore の合成、下限判定、根候補の上位選択と上限を検証する" }
}
*/
void test_score_and_root_selection() {
    kadoka::pure_seismic::SeismicScoreWeights weights;
    weights.alpha = 2.0;
    weights.beta = 3.0;
    weights.gamma = 0.5;
    const auto score = kadoka::pure_seismic::ComputeSeismicScore({1.0, 2.0, 4.0}, weights, 3.0);
    require(near(score.score, 10.0), "SeismicScore は 2*1 + 3*2 + 0.5*4 = 10 のはずです");
    require(score.passes_floor, "基礎評価4は下限3を満たすはずです");
    require(!kadoka::pure_seismic::ComputeSeismicScore({1.0, 2.0, 4.0}, weights, 5.0).passes_floor,
            "基礎評価4は下限5を満たさないはずです");

    expect_throw([&] { kadoka::pure_seismic::ComputeSeismicScore({NAN, 0.0, 0.0}, weights, 0.0); },
                 "NaN の入力を拒否する必要があります");

    const std::vector<kadoka::pure_seismic::SeismicScore> scores = {
        {5.0, true}, {9.0, false}, {7.0, true}, {7.0, true}, {1.0, true}};
    const auto top2 = kadoka::pure_seismic::SelectRootCandidates(scores, 2);
    require(top2 == std::vector<std::size_t>({2, 3}), "下限を満たす上位2候補は 2 と 3 のはずです");
    const auto top = kadoka::pure_seismic::SelectRootCandidates(scores, 3);
    require(top == std::vector<std::size_t>({2, 3, 0}), "同点は添字の小さい順で、下限未満は除くはずです");

    expect_throw([&] { kadoka::pure_seismic::SelectRootCandidates(scores, 0); }, "top_n 0 を拒否する必要があります");
    expect_throw([&] { kadoka::pure_seismic::SelectRootCandidates(scores, kMaxRootTopN + 1); },
                 "top_n の上限超過を拒否する必要があります");
}

} // namespace

int main() {
    try {
        test_rejects_invalid_graph();
        test_chain_propagation_is_bounded();
        test_stability_blocks_transmission();
        test_cycle_terminates();
        test_map_is_probe_mean();
        test_probe_set_is_validated();
        test_map_is_sorted_and_deterministic();
        test_epicenter();
        test_fault_line_follows_hot_chain();
        test_fault_line_is_bounded();
        test_score_and_root_selection();
    } catch (const std::exception& error) {
        std::cerr << "pure_seismic_radar_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_seismic_radar_test passed\n";
    return 0;
}
