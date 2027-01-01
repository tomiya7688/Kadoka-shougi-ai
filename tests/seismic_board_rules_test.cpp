#include "kadoka/seismic/seismic_board_rules.hpp"
#include "kadoka/seismic/seismic_radar.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::seismic::BoardCell;
using kadoka::seismic::build_structural_graph;
using kadoka::seismic::key_square_occupation_sensitivity;
using kadoka::seismic::mobility_reduction_sensitivity;
using kadoka::seismic::StructuralEdge;
using kadoka::seismic::StructuralGraph;
using kadoka::seismic::StructuralNode;

int g_failures = 0;

/* {
  "責務": "[consume: 戻り値を捨てることを明示する検査補助（[[nodiscard]] の警告を避ける）]",
  "処理": "[1: 引数を受け取って何もしない]",
  "引数": "[value: 捨てる値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
template <typename T> void consume(const T& value) {
    static_cast<void>(value);
}

/* {
  "責務": "[check: 条件が偽なら失敗を数えて表示する検査補助]",
  "処理": "[1: 条件が真なら何もしない] [2: 偽なら失敗数を増やし、ラベルを表示する]",
  "引数": "[condition: 検査する条件] [label: 検査の名前]",
  "戻り値": "[なし]",
  "副作用": "[標準出力へ失敗を書く]",
  "エラー": "[なし]"
} */
void check(bool condition, const std::string& label) {
    if (!condition) {
        ++g_failures;
        std::cout << "FAIL: " << label << "\n";
    }
}

/* {
  "責務": "[near: 2つの実数が許容誤差内で等しいかを返す検査補助]",
  "処理": "[1: 差の絶対値を許容誤差と比べる]",
  "引数": "[a: 比較する値] [b: 比較する値] [tolerance: 許容誤差]",
  "戻り値": "[ok: 許容誤差内なら真]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "[expect_throw: 動作が指定の例外を投げることを検査する補助]",
  "処理": "[1: 動作を実行する] [2: 例外 E が投げられれば成功として数えない] [3: 投げられなければ失敗を数える]",
  "引数": "[label: 検査の名前] [action: 実行する動作]",
  "戻り値": "[なし]",
  "副作用": "[失敗時は失敗数を増やす]",
  "エラー": "[E 以外の例外は失敗として数える]"
} */
template <typename E> void expect_throw(const std::string& label, const std::function<void()>& action) {
    try {
        action();
    } catch (const E&) {
        return;
    } catch (...) {
        check(false, label + "（想定外の例外）");
        return;
    }
    check(false, label + "（例外が投げられなかった）");
}

/* {
  "責務": "[empty_cells: 81升がすべて空の入力を作る検査補助]",
  "処理": "[1: 既定の BoardCell を81個並べる]",
  "引数": "[なし]",
  "戻り値": "[cells: 空の升の入力]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::vector<BoardCell> empty_cells() {
    return std::vector<BoardCell>(81);
}

/* {
  "責務": "[node_by_id: 節点の識別子から節点を探す検査補助]",
  "処理": "[1: 節点の一覧を先頭から見て識別子が一致するものを返す] [2: 無ければ nothing 相当の null を返す]",
  "引数": "[graph: 構造グラフ] [id: 節点の識別子]",
  "戻り値": "[node: 見つかった節点（無ければ null）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
const StructuralNode* node_by_id(const StructuralGraph& graph, std::uint32_t id) {
    for (const StructuralNode& node : graph.nodes) {
        if (node.id == id)
            return &node;
    }
    return nullptr;
}

/* {
  "責務": "[has_edge: 支えから依存先への辺があるかを返す検査補助]",
  "処理": "[1: 辺の一覧で支えと依存先が一致するものを探す]",
  "引数": "[graph: 構造グラフ] [support: 支え側の識別子] [dependent: 依存先の識別子]",
  "戻り値": "[found: 見つかれば真]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool has_edge(const StructuralGraph& graph, std::uint32_t support, std::uint32_t dependent) {
    for (const StructuralEdge& edge : graph.edges) {
        if (edge.support == support && edge.dependent == dependent)
            return true;
    }
    return false;
}

/* {
  "責務": "[test_graph_rule: 盤面規則の節点（安定度の3段階）と同じ側の隣接の辺を検査する]",
  "処理": "[1: 升40（駒、攻めだけ）・41（駒、守りと攻め）・42（後手の駒、守り）・43（先手の駒、守りだけ）を置く] [2: 節点の安定度を確かめる] [3: 同じ側で隣り合う40と41の両向きの辺だけがあることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[なし]"
} */
void test_graph_rule() {
    std::vector<BoardCell> cells = empty_cells();
    cells[40] = BoardCell{true, 0, false, true};
    cells[41] = BoardCell{true, 0, true, true};
    cells[42] = BoardCell{true, 1, true, false};
    cells[43] = BoardCell{true, 0, true, false};

    const StructuralGraph graph = build_structural_graph(cells);
    check(graph.nodes.size() == 4, "規則: 駒のある升ごとに節点を1つ作る");

    const StructuralNode* attacked_only = node_by_id(graph, 40);
    const StructuralNode* contested = node_by_id(graph, 41);
    const StructuralNode* defended_only = node_by_id(graph, 43);
    check(attacked_only != nullptr && near(attacked_only->stability, 0.0), "規則: 相手の利きだけの升の安定度は 0");
    check(contested != nullptr && near(contested->stability, 0.5), "規則: 両側の利きがある升の安定度は 0.5");
    check(defended_only != nullptr && near(defended_only->stability, 1.0), "規則: 守りだけの升の安定度は 1");
    check(attacked_only != nullptr && attacked_only->square == 40 &&
              attacked_only->type == kadoka::seismic::StructuralFeatureType::MaterialSupport,
          "規則: 節点の升と種類（MaterialSupport）");

    // 40と41だけが同じ側で隣り合う。41と42・42と43は側が違い、40と43は隣ではないので辺は40と41の間だけ
    check(graph.edges.size() == 2, "規則: 同じ側で隣り合う駒の両向きの辺だけ作る");
    check(has_edge(graph, 40, 41) && has_edge(graph, 41, 40), "規則: 同じ側の隣接は両向きに辺を作る");
    check(!has_edge(graph, 41, 42) && !has_edge(graph, 42, 41), "規則: 側が違う隣接には辺を作らない");
    for (const StructuralEdge& edge : graph.edges) {
        check(near(edge.coupling, 0.5), "規則: 隣接の伝わりやすさは 0.5（#390 の仮の値）");
    }
}

/* {
  "責務": "[test_graph_is_analyzable: 盤面規則の構造グラフが震度解析で扱えることを検査する]",
  "処理": "[1: 盤面の入力から構造グラフを作る] [2: analyze_seismic で解析し、節点数の一致を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[解析が例外を投げた場合は失敗として数える]"
} */
void test_graph_is_analyzable() {
    std::vector<BoardCell> cells = empty_cells();
    cells[40] = BoardCell{true, 0, false, true};
    cells[41] = BoardCell{true, 0, true, true};
    cells[60] = BoardCell{true, 1, true, false};
    const StructuralGraph graph = build_structural_graph(cells);
    try {
        const auto analysis = kadoka::seismic::analyze_seismic(graph, kadoka::seismic::SeismicParams{});
        check(analysis.map.nodes.size() == 3, "解析: 盤面の節点数と震度地図の節点数が一致する");
    } catch (const std::exception& error) {
        check(false, std::string("解析: 盤面の構造グラフが例外を投げた: ") + error.what());
    }

    const StructuralGraph empty = build_structural_graph(empty_cells());
    check(empty.nodes.empty() && empty.edges.empty(), "規則: 駒が無い盤面は節点も辺も作らない");
}

/* {
  "責務": "[test_rule_errors: 盤面規則の不正な入力の拒否を検査する]",
  "処理": "[1: 升の数が81でない入力を拒否する] [2: 駒の側が0と1以外の入力を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[なし]"
} */
void test_rule_errors() {
    const std::vector<BoardCell> short_cells(80);
    expect_throw<std::invalid_argument>("拒否: 升の数が81でない",
                                        [&short_cells] { consume(build_structural_graph(short_cells)); });

    std::vector<BoardCell> bad_side = empty_cells();
    bad_side[0] = BoardCell{true, 2, false, false};
    expect_throw<std::invalid_argument>("拒否: 駒の側が範囲外",
                                        [&bad_side] { consume(build_structural_graph(bad_side)); });
}

/* {
  "責務": "[test_probe_sensitivity: 玉の probe（KeySquareOccupation・MobilityReduction）の感度の式と範囲を検査する]",
  "処理": "[1: 占有数 0・2・8 の感度を確かめる] [2: 合法手の減少量の感度を手計算で確かめる] [3: 範囲外の入力を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[なし]"
} */
void test_probe_sensitivity() {
    check(near(key_square_occupation_sensitivity(0), 0.0), "玉: 周辺に駒が無ければ占有の感度は 0");
    check(near(key_square_occupation_sensitivity(2), 0.25), "玉: 周辺の駒2つは感度 0.25");
    check(near(key_square_occupation_sensitivity(8), 1.0), "玉: 周辺が全て埋まれば感度 1");

    // 玉が行けうる升5つのうち合法手が1つなら、減少は4 / 8
    check(near(mobility_reduction_sensitivity(5, 1), 0.5), "玉: 行けうる5升のうち合法手1なら減少の感度は 0.5");
    check(near(mobility_reduction_sensitivity(3, 3), 0.0), "玉: 合法手が減らなければ感度は 0");
    check(near(mobility_reduction_sensitivity(0, 0), 0.0), "玉: 行けうる升が無ければ感度は 0");

    expect_throw<std::invalid_argument>("玉: 占有数が9", [] { consume(key_square_occupation_sensitivity(9)); });
    expect_throw<std::invalid_argument>("玉: 占有数が負", [] { consume(key_square_occupation_sensitivity(-1)); });
    expect_throw<std::invalid_argument>("玉: 合法手が行けうる数を超える",
                                        [] { consume(mobility_reduction_sensitivity(3, 4)); });
    expect_throw<std::invalid_argument>("玉: 行けうる数が9", [] { consume(mobility_reduction_sensitivity(9, 0)); });
}

} // namespace

int main() {
    test_graph_rule();
    test_graph_is_analyzable();
    test_rule_errors();
    test_probe_sensitivity();
    if (g_failures != 0) {
        std::cout << "seismic_board_rules_test: 失敗 " << g_failures << " 件\n";
        return 1;
    }
    std::cout << "seismic_board_rules_test: 成功\n";
    return 0;
}
