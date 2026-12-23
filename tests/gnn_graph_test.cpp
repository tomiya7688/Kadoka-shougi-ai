#include "kadoka/gnn_graph/graph.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::gnn_graph;

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "処理": [
    "1: 条件を確認する",
    "2: falseなら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": []
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "throws_invalid_argument": "関数が std::invalid_argument を投げるかを判定する" },
  "処理": [
    "1: 関数を実行する",
    "2: invalid_argument が投げられたら真を返す",
    "3: 例外が無い、または別の例外なら偽を返す"
  ],
  "引数": { "fn": "実行する関数" },
  "戻り値": { "thrown": "invalid_argument が投げられたかどうか" },
  "副作用": {},
  "エラー": {},
  "補足": ["テストの期待値を確かめるためだけに使う"]
}
*/
template <typename Fn> bool throws_invalid_argument(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

/*
{
  "責務": { "near": "2つの実数が許容差内で等しいかを判定する" },
  "処理": [
    "1: 差の絶対値を求める",
    "2: 許容差以下かを返す"
  ],
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容差"
  },
  "戻り値": { "same": "許容差以内ならtrue" },
  "副作用": {},
  "エラー": {},
  "補足": ["既定の許容差は1e-9とする"]
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": { "test_square_grid": "9x9の升の頂点数、辺数、隅と中央の隣接数を検査する" },
  "処理": [
    "1: 頂点数81と全頂点がSquareであることを確かめる",
    "2: 辺数272と全辺がAdjacencyであることを確かめる",
    "3: 隅の隣接が3、中央の隣接が8であることを確かめる",
    "4: 検査を満たすことを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": { "std::runtime_error": "期待と異なる場合" },
  "補足": ["辺の数は横72、縦72、斜め128の合計272本（#266）"]
}
*/
void test_square_grid() {
    const auto grid = make_square_grid();
    check(grid.vertices.size() == 81, "升の頂点数は81");
    for (const auto kind : grid.vertices)
        check(kind == VertexKind::Square, "全頂点は升");
    check(grid.edges.size() == 272, "升の隣接辺は272本");
    for (const auto& edge : grid.edges)
        check(edge.kind == EdgeKind::Adjacency, "升の辺は隣接");
    check(inspect_graph(grid).empty(), "升のグラフは検査を満たす");

    const auto adjacency = neighbors(grid);
    // 1一（左上の隅）の隣接は3
    check(adjacency[0].size() == 3, "隅の隣接は3");
    // 5五（中央）の隣接は8
    check(adjacency[4 * 9 + 4].size() == 8, "中央の隣接は8");
}

/*
{
  "責務": { "test_inspection": "辺の端点の範囲外と、同じ種類の重複を検出し、別種類の同じ組は許すことを検査する" },
  "処理": [
    "1: 正しい小さなグラフが違反なしになることを確かめる",
    "2: 範囲外の端点が違反になることを確かめる",
    "3: 順序を入れ替えた同じ種類の重複が違反になることを確かめる",
    "4: 別種類の同じ2頂点は違反にならないことを確かめる",
    "5: 違反のあるグラフで隣接を作ると例外になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": { "std::runtime_error": "期待と異なる場合" },
  "補足": ["重複は種類と2頂点の組で判定する（#266）"]
}
*/
void test_inspection() {
    Graph valid;
    valid.vertices = {VertexKind::Piece, VertexKind::Square};
    valid.edges = {Edge{0, 1, EdgeKind::Occupancy}};
    check(inspect_graph(valid).empty(), "正しいグラフは違反なし");

    Graph out_of_range = valid;
    out_of_range.edges.push_back(Edge{0, 2, EdgeKind::Attack});
    check(inspect_graph(out_of_range).size() == 1, "範囲外の端点を1件検出");
    check(throws_invalid_argument([&] { neighbors(out_of_range); }), "範囲外のグラフで隣接を作ると例外");

    Graph duplicated = valid;
    duplicated.edges.push_back(Edge{1, 0, EdgeKind::Occupancy});
    check(inspect_graph(duplicated).size() == 1, "順序だけ違う同種の辺は重複");

    Graph other_kind = valid;
    other_kind.edges.push_back(Edge{1, 0, EdgeKind::Attack});
    check(inspect_graph(other_kind).empty(), "別種類の同じ2頂点は重複ではない");
}

/*
{
  "責務": { "test_mean_aggregate": "頂点ごとの平均、隣接なしの0、入力の不整合での例外を検査する" },
  "処理": [
    "1: 3頂点の一直線の平均が期待どおりかを確かめる",
    "2: 隣接のない頂点が0になることを確かめる",
    "3: 特徴量の数の不一致と次元の不一致で例外になることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": { "std::runtime_error": "期待と異なる場合" },
  "補足": ["一直線は 0-1-2 の隣接で、中央は両隣の平均を受け取る"]
}
*/
void test_mean_aggregate() {
    Graph line;
    line.vertices = {VertexKind::Piece, VertexKind::Piece, VertexKind::Piece, VertexKind::Piece};
    line.edges = {Edge{0, 1, EdgeKind::PieceRelation}, Edge{1, 2, EdgeKind::PieceRelation}};

    const std::vector<std::vector<double>> features{{1.0, 10.0}, {2.0, 20.0}, {3.0, 30.0}, {5.0, 50.0}};
    const auto aggregated = mean_aggregate(line, features);
    // 0の隣接は1だけ。1の隣接は0と2。2の隣接は1だけ
    check(near(aggregated[0][0], 2.0) && near(aggregated[0][1], 20.0), "頂点0の平均");
    check(near(aggregated[1][0], 2.0) && near(aggregated[1][1], 20.0), "頂点1の平均");
    check(near(aggregated[2][0], 2.0) && near(aggregated[2][1], 20.0), "頂点2の平均");
    // 頂点3は隣接がないので0
    check(near(aggregated[3][0], 0.0) && near(aggregated[3][1], 0.0), "隣接なしは0");

    check(throws_invalid_argument([&] { mean_aggregate(line, std::vector<std::vector<double>>{{1.0}}); }),
          "特徴量の数の不一致は例外");
    check(throws_invalid_argument(
              [&] { mean_aggregate(line, std::vector<std::vector<double>>{{1.0}, {1.0, 2.0}, {1.0}, {1.0}}); }),
          "次元の不一致は例外");
}

} // namespace

int main() {
    try {
        test_square_grid();
        test_inspection();
        test_mean_aggregate();
    } catch (const std::exception& error) {
        std::cerr << "gnn_graph_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "gnn_graph_test passed\n";
    return 0;
}
