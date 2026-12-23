#include "kadoka/seismic/seismic_radar.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::seismic;

/*
{
  "責務": {
    "check": "条件がfalseなら失敗を表示し、失敗数を増やす"
  },
  "処理": ["1: 条件を確かめる", "2: 偽なら名前を表示して失敗数を増やす"],
  "引数": {"condition": "確かめる条件", "name": "検査名", "failures": "失敗数"},
  "戻り値": "なし",
  "副作用": "失敗時は標準出力に表示し、failures を増やす",
  "エラー": "なし"
}
*/
void check(bool condition, const std::string& name, int& failures) {
    if (!condition) {
        std::cerr << "FAILED: " << name << '\n';
        ++failures;
    }
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で等しいかを返す"
  },
  "処理": ["1: 差の絶対値が許容差以下か確かめる"],
  "引数": {"a": "値1", "b": "値2"},
  "戻り値": "許容差内なら true",
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

/*
{
  "責務": {
    "chain_graph": "支え→依存の直線の構造グラフ（安定度と結合を指定できる）を作る"
  },
  "処理": ["1: 各ノードを id 順・指定の地点と安定度で作る", "2: 隣り合うノードを指定の結合で結ぶ"],
  "引数": {"squares": "各ノードの地点", "stabilities": "各ノードの安定度", "couplings": "隣接の結合（長さ は ノード数-1）", "type": "ノードの種類"},
  "戻り値": "構造グラフ",
  "副作用": "なし",
  "エラー": "なし"
}
*/
StructuralGraph chain_graph(const std::vector<int>& squares, const std::vector<double>& stabilities,
                            const std::vector<double>& couplings, StructuralFeatureType type) {
    StructuralGraph graph;
    for (std::size_t i = 0; i < squares.size(); ++i) {
        graph.nodes.push_back(StructuralNode{static_cast<StructuralNodeId>(i), type, squares[i], stabilities[i]});
    }
    for (std::size_t i = 0; i + 1 < squares.size(); ++i) {
        graph.edges.push_back(
            StructuralEdge{static_cast<StructuralNodeId>(i), static_cast<StructuralNodeId>(i + 1), couplings[i]});
    }
    return graph;
}

/*
{
  "責務": "構造グラフと設定の範囲検査（重複・未知の id・自己ループ・範囲外）が例外を投げることを確かめる"
}
*/
void test_validation(int& failures) {
    StructuralGraph ok = chain_graph({0, 1}, {0.5, 0.5}, {0.5}, StructuralFeatureType::Defender);
    try {
        validate_structural_graph(ok);
    } catch (...) {
        check(false, "正しいグラフは検査を通る", failures);
    }

    StructuralGraph dup = ok;
    dup.nodes[1].id = 0;
    bool threw = false;
    try {
        validate_structural_graph(dup);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "ノード id の重複を拒否する", failures);

    StructuralGraph unknown = ok;
    unknown.edges[0].dependent = 9;
    threw = false;
    try {
        validate_structural_graph(unknown);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "未知の id を参照する辺を拒否する", failures);

    StructuralGraph loop = ok;
    loop.edges[0].dependent = 0;
    threw = false;
    try {
        validate_structural_graph(loop);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "自己ループを拒否する", failures);

    StructuralGraph bad_square = ok;
    bad_square.nodes[0].square = 81;
    threw = false;
    try {
        validate_structural_graph(bad_square);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "地点 81 を拒否する", failures);

    StructuralGraph bad_stability = ok;
    bad_stability.nodes[0].stability = 1.5;
    threw = false;
    try {
        validate_structural_graph(bad_stability);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "安定度 1.5 を拒否する", failures);

    SeismicConfig config;
    config.important_squares = 17; // #390 上限超過の検査
    threw = false;
    try {
        validate_config(config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "重要地点 17 を拒否する", failures);
}

/*
{
  "責務": "固定 probe 集合が固定順で先頭から作られ、範囲外を拒否することを確かめる"
}
*/
void test_fixed_probe_set(int& failures) {
    const std::vector<Probe> probes = fixed_probe_set(4, 0.25);
    check(probes.size() == 4, "probe は 4 個作られる", failures);
    check(probes[0].kind == ProbeKind::ControlPressure, "固定順の先頭は control pressure", failures);
    check(probes[3].kind == ProbeKind::LineOpenClose, "固定順の4番目は line open/close", failures);
    bool threw = false;
    try {
        fixed_probe_set(5, 0.25);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "probe 数 5 は上限超過として拒否する", failures);
    threw = false;
    try {
        fixed_probe_set(1, 0.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "大きさ 0 は拒否する", failures);
}

/*
{
  "責務": "有界な伝播の数値（局所損傷・伝播損傷・深さ・広がり・増幅率）が手計算と一致することを確かめる"
}
*/
void test_apply_probe(int& failures) {
    // A(安定0.2, 脆さ0.8) -> B(安定0.4) -> C(安定0.0) -> D(安定0.5)
    StructuralGraph graph;
    graph.nodes = {
        {0, StructuralFeatureType::SquareControl, 10, 0.2},
        {1, StructuralFeatureType::Defender, 10, 0.4},
        {2, StructuralFeatureType::Defender, 11, 0.0},
        {3, StructuralFeatureType::Defender, 12, 0.5},
    };
    graph.edges = {{0, 1, 0.5}, {1, 2, 1.0}, {2, 3, 0.5}};
    const Probe probe{ProbeKind::ControlPressure, 0.5};

    // 局所損傷 = 0.5*0.8 = 0.4。層1 = 0.4*0.5*0.6 = 0.12、層2 = 0.12*1*1 = 0.12、層3 = 0.12*0.5*0.5 = 0.03
    const SeismicResult full = apply_probe(graph, 10, probe, 3);
    check(near(full.local_damage, 0.4), "局所損傷は 0.4", failures);
    check(near(full.propagated_damage, 0.27), "伝播損傷は 0.27", failures);
    check(full.propagation_depth == 3, "深さは上限の 3", failures);
    check(full.propagation_breadth == 3, "広がりは 3 ノード", failures);
    check(near(full.amplification, (0.4 + 0.27) / 0.4), "増幅率は (局所+伝播)/局所", failures);

    // 深さ1で止める（無限の伝播はしない）
    const SeismicResult shallow = apply_probe(graph, 10, probe, 1);
    check(near(shallow.propagated_damage, 0.12), "深さ1では層1だけ伝わる", failures);
    check(shallow.propagation_depth == 1, "深さ1の深さは 1", failures);

    // 対象の種類・地点が合わなければ損傷は0
    const SeismicResult none = apply_probe(graph, 40, probe, 3);
    check(near(none.local_damage, 0.0) && near(none.propagated_damage, 0.0), "地点が合わなければ損傷は0", failures);
    check(near(none.amplification, 0.0) && none.propagation_depth == 0, "損傷0なら増幅率0・深さ0", failures);

    // 循環でも層の上限で止まる
    StructuralGraph cycle;
    cycle.nodes = {{0, StructuralFeatureType::SquareControl, 5, 0.0}, {1, StructuralFeatureType::Defender, 5, 0.0}};
    cycle.edges = {{0, 1, 1.0}, {1, 0, 1.0}};
    const SeismicResult loop = apply_probe(cycle, 5, Probe{ProbeKind::ControlPressure, 1.0}, 3);
    check(loop.propagation_depth == 3, "循環は深さ上限で止まる", failures);
    check(std::isfinite(loop.propagated_damage) && loop.propagated_damage <= 3.0, "循環でも損傷は有限で上限内",
          failures);
}

/*
{
  "責務": "SeismicMap の決定性・重要地点の上限・震源・断層線を確かめる"
}
*/
void test_build_seismic_map(int& failures) {
    // 地点0の支え(脆い)→地点1→地点2 の断層線と、安定した孤立地点
    StructuralGraph graph;
    graph.nodes = {
        {0, StructuralFeatureType::SquareControl, 0, 0.0},
        {1, StructuralFeatureType::Defender, 1, 0.1},
        {2, StructuralFeatureType::Attacker, 2, 0.2},
        {3, StructuralFeatureType::Defender, 40, 1.0},
    };
    graph.edges = {{0, 1, 0.9}, {1, 2, 0.9}};

    SeismicConfig config;
    const SeismicMap first = build_seismic_map(graph, config);
    const SeismicMap second = build_seismic_map(graph, config);
    check(first.squares.size() == second.squares.size(), "同じ入力は同じ数の地点を返す", failures);
    bool same = first.squares.size() == second.squares.size() && first.fault_lines.size() == second.fault_lines.size();
    for (std::size_t i = 0; same && i < first.squares.size(); ++i) {
        same = first.squares[i].square == second.squares[i].square &&
               near(first.squares[i].intensity, second.squares[i].intensity);
    }
    check(same, "同じ入力は同じ震度の地図を返す（決定性）", failures);

    check(first.squares.size() == 4, "ノードのある4地点だけを重要地点にする", failures);
    check(first.fault_lines.size() == 1, "脆い支えを持たない起点からの断層線は1本", failures);
    if (!first.fault_lines.empty()) {
        const FaultLine& line = first.fault_lines.front();
        check(line.nodes == std::vector<StructuralNodeId>({0, 1, 2}), "断層線は 0→1→2 の順", failures);
        check(near(line.strength, (1.0 + 0.9 + 0.8) / 3.0), "断層線の強度は脆さの平均", failures);
    }
    check(first.epicenter.has_value(), "震源がある", failures);
    if (first.epicenter.has_value()) {
        bool found = false;
        for (const SquareSeismic& s : first.squares) {
            if (s.square == *first.epicenter) {
                found = true;
                for (const SquareSeismic& t : first.squares) {
                    check(s.intensity >= t.intensity, "震源は最大の震度を持つ", failures);
                }
            }
        }
        check(found, "震源は重要地点の中にある", failures);
    }

    // 重要地点は上限で切る
    SeismicConfig small;
    small.important_squares = 2;
    check(build_seismic_map(graph, small).squares.size() == 2, "重要地点は上限 2 で切る", failures);

    // 脆さが無い（全部安定）なら震源は空
    StructuralGraph stable = graph;
    for (StructuralNode& node : stable.nodes) {
        node.stability = 1.0;
    }
    const SeismicMap calm = build_seismic_map(stable, config);
    check(!calm.epicenter.has_value(), "震度が0なら震源は空", failures);
    check(calm.fault_lines.empty(), "脆さが無ければ断層線は無い", failures);
}

} // namespace

int main() {
    int failures = 0;
    test_validation(failures);
    test_fixed_probe_set(failures);
    test_apply_probe(failures);
    test_build_seismic_map(failures);
    if (failures != 0) {
        std::cerr << failures << " 件失敗\n";
        return 1;
    }
    std::cout << "seismic_radar_test: OK\n";
    return 0;
}
