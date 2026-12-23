#pragma once

/*
{
  "責務": { "gnn_graph": "盤面の升・駒・駒同士の関係を頂点と辺のグラフとして表し、隣接の表現、頂点ごとの平均集約、グラフの検査を提供する" },
  "補足": [
    "依存: 標準ライブラリのみ。Core の Position には依存しない",
    "未実装（依存: 学習基盤）: GNN の重み、学習、推論",
    "未実装（依存: Core）: 盤面から本グラフを生成する接続",
    "升の番号は 9 x 9 の盤で rank * 9 + file とする（#266）"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::gnn_graph {

/*
{
  "責務": { "kBoardFiles, kBoardRanks": "将棋盤の筋数と段数を表す（#266 の升の表現に合わせる）" }
}
*/
inline constexpr std::size_t kBoardFiles = 9;
inline constexpr std::size_t kBoardRanks = 9;

/*
{
  "責務": { "VertexKind": "頂点の種類（升または駒）を表す" },
  "フィールド": {
    "Square": "盤面の1つの升",
    "Piece": "盤上または持駒の1つの駒"
  }
}
*/
enum class VertexKind : std::uint8_t {
    Square = 0,
    Piece,
};

/*
{
  "責務": { "EdgeKind": "辺の種類（隣接、占有、利き、駒同士の関係）を表す" },
  "フィールド": {
    "Adjacency": "升と升の隣接（8方向の隣）",
    "Occupancy": "駒と、その駒がいる升との関係",
    "Attack": "駒が升または駒へ利いている関係",
    "PieceRelation": "駒と駒の関係（同じ色の隣接など）"
  }
}
*/
enum class EdgeKind : std::uint8_t {
    Adjacency = 0,
    Occupancy,
    Attack,
    PieceRelation,
};

/*
{
  "責務": { "Edge": "頂点の添字の組と辺の種類で1本の辺を表す" },
  "フィールド": {
    "from": "辺の始点の頂点添字",
    "to": "辺の終点の頂点添字",
    "kind": "辺の種類"
  },
  "補足": ["無向の隣接は1本の辺として保存し、始点と終点の順は問わない"]
}
*/
struct Edge {
    std::size_t from = 0;
    std::size_t to = 0;
    EdgeKind kind = EdgeKind::Adjacency;
};

/*
{
  "責務": { "Graph": "頂点の種類の列と辺の列を保持する単純なグラフ" },
  "フィールド": {
    "vertices": "頂点の種類。添字が頂点の番号になる",
    "edges": "辺の列。添字は辺の挿入順"
  },
  "補足": ["生成直後は検査しない。使う前に inspect_graph で検査する"]
}
*/
struct Graph {
    std::vector<VertexKind> vertices;
    std::vector<Edge> edges;
};

/*
{
  "責務": { "make_square_grid": "9 x 9 の81升を頂点とし、8方向の隣接を辺とするグラフを作る" },
  "処理": [
    "1: 升を rank * 9 + file の順に Square 頂点として並べる",
    "2: 各升について右、下、右下、左下の隣だけを辺にし、1組に1本だけ作る"
  ],
  "引数": {},
  "戻り値": { "graph": "81頂点、272本の Adjacency 辺を持つグラフ" },
  "副作用": {},
  "エラー": {},
  "補足": ["辺の数は横72、縦72、斜め128の合計272本（#266）"]
}
*/
Graph make_square_grid();

/*
{
  "責務": { "inspect_graph": "グラフが検査を満たすかを調べ、違反を文字列で返す" },
  "処理": [
    "1: 各辺の始点と終点が頂点数の範囲内かを調べる",
    "2: 同じ種類で同じ2頂点を結ぶ辺が重複しないかを調べる（始点と終点の順は問わない）",
    "3: 違反ごとに説明を1件ずつ追加する"
  ],
  "引数": { "graph": "検査するグラフ" },
  "戻り値": { "issues": "違反の説明の列。空ならグラフは検査を満たす" },
  "副作用": {},
  "エラー": {},
  "補足": ["異なる種類の辺が同じ2頂点を結ぶことは重複とみなさない"]
}
*/
std::vector<std::string> inspect_graph(const Graph& graph);

/*
{
  "責務": { "neighbors": "各頂点の隣接する頂点の添字を、無向の関係として一覧にする" },
  "処理": [
    "1: inspect_graph で検査し、違反があれば例外を投げる",
    "2: 各辺の両端を、互いの隣接として辺の挿入順に追加する",
    "3: 自己ループは1回だけ追加する"
  ],
  "引数": { "graph": "隣接を作るグラフ（検査を満たすこと）" },
  "戻り値": { "adjacency": "頂点ごとの隣接頂点の添字の列" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "検査に違反するグラフが渡された場合" },
  "補足": ["隣接の表現は隣接リストであり、行列は作らない"]
}
*/
std::vector<std::vector<std::size_t>> neighbors(const Graph& graph);

/*
{
  "責務": { "mean_aggregate": "各頂点の特徴量を、その隣接頂点の特徴量の平均で置き換える" },
  "処理": [
    "1: 特徴量の数が頂点数と一致し、全頂点で次元が同じかを調べる",
    "2: 各頂点について隣接頂点の特徴量を次元ごとに合計し、隣接数で割る",
    "3: 隣接がない頂点は全要素が0の特徴量を返す"
  ],
  "引数": {
    "graph": "集約に使うグラフ（検査を満たすこと）",
    "features": "頂点ごとの特徴量。添字は頂点の番号"
  },
  "戻り値": { "aggregated": "頂点ごとの集約後の特徴量" },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "グラフが検査に違反する、特徴量の数が頂点数と違う、または次元が揃わない場合"
  },
  "補足": [
    "隣接がない頂点を0で埋めるのは、平均の定義が無いための既定の値である（#266）",
    "学習本体の重みは持たない。学習基盤（依存）で重み付けを加える"
  ]
}
*/
std::vector<std::vector<double>> mean_aggregate(const Graph& graph, const std::vector<std::vector<double>>& features);

} // namespace kadoka::gnn_graph
