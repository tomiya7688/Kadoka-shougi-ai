#include "kadoka/position.hpp"
#include "kadoka/seismic/seismic_board_adapter.hpp"
#include "kadoka/seismic/seismic_radar.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::seismic::analyze_seismic;
using kadoka::seismic::board_cells_from_position;
using kadoka::seismic::BoardCell;
using kadoka::seismic::king_probe_features;
using kadoka::seismic::SeismicParams;
using kadoka::seismic::structural_graph_from_position;
using kadoka::shogi::Position;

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
  "責務": "[test_startpos_cells: 平手の局面から盤面規則の入力を作り、駒の数と側を検査する]",
  "処理": "[1: 平手の局面の入力を作る] [2: 駒のある升の数が40で、先手と後手が20ずつであることを確かめる] [3: 駒の無い升が空であることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[なし]"
} */
void test_startpos_cells() {
    const std::vector<BoardCell> cells = board_cells_from_position(Position::startpos());
    check(cells.size() == 81, "入力: 升の数は81");
    int occupied = 0;
    int black = 0;
    int white = 0;
    for (const BoardCell& cell : cells) {
        if (!cell.occupied)
            continue;
        ++occupied;
        if (cell.side == 0)
            ++black;
        if (cell.side == 1)
            ++white;
    }
    check(occupied == 40, "入力: 平手の駒は40");
    check(black == 20 && white == 20, "入力: 先手と後手の駒は20ずつ");
}

/* {
  "責務": "[test_startpos_graph: 平手の局面から構造グラフを作り、震度解析で扱えることを検査する]",
  "処理": "[1: 平手の局面から構造グラフを作る] [2: 節点が40、辺が空でないことを確かめる] [3: analyze_seismic が例外を投げずに同じ節点数の震度地図を返すことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[解析が例外を投げた場合は失敗として数える]"
} */
void test_startpos_graph() {
    const auto graph = structural_graph_from_position(Position::startpos());
    check(graph.nodes.size() == 40, "グラフ: 平手の節点は40");
    check(!graph.edges.empty(), "グラフ: 平手には同じ側の隣接の辺がある");
    try {
        const auto analysis = analyze_seismic(graph, SeismicParams{});
        check(analysis.map.nodes.size() == 40, "グラフ: 震度地図の節点数は40");
    } catch (const std::exception& error) {
        check(false, std::string("グラフ: 平手の構造グラフの解析が例外: ") + error.what());
    }
}

/* {
  "責務": "[test_startpos_king_probes: 平手の先手の玉の probe の感度を手計算の値と比べる]",
  "処理": "[1: 5九の玉の8近傍のうち駒のある数（金と金の2つ）から KeySquareOccupation を求め 0.25 と比べる] [2: 玉が行けうる3升（4八・5八・6八）は利きに塞がれないので MobilityReduction は 0 と比べる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[なし]"
} */
void test_startpos_king_probes() {
    const auto features = king_probe_features(Position::startpos());
    check(near(features.key_square_occupation, 0.25), "玉: 平手の先手の玉の周辺の占有は 2 / 8");
    check(near(features.mobility_reduction, 0.0), "玉: 平手の先手の玉の合法手は減らない");
}

/* {
  "責務": "[test_king_probe_errors: 手番側の玉が無い局面を拒否することを検査する]",
  "処理": "[1: 空の局面（玉が無い）で king_probe_features を呼び、invalid_argument を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[失敗数を増やすことがある]",
  "エラー": "[なし]"
} */
void test_king_probe_errors() {
    const Position empty;
    expect_throw<std::invalid_argument>("玉: 手番側の玉が無い局面", [&empty] { consume(king_probe_features(empty)); });
}

} // namespace

int main() {
    test_startpos_cells();
    test_startpos_graph();
    test_startpos_king_probes();
    test_king_probe_errors();
    if (g_failures != 0) {
        std::cout << "seismic_board_adapter_test: 失敗 " << g_failures << " 件\n";
        return 1;
    }
    std::cout << "seismic_board_adapter_test: 成功\n";
    return 0;
}
