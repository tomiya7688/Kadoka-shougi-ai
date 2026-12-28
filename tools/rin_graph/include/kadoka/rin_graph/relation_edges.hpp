#pragma once

#include "kadoka/position.hpp"
#include "kadoka/rin_graph/graph_schema.hpp"

#include <vector>

namespace kadoka::shogi::rin {

/* {
  "責務": { "build_relation_edges": "Core の既存 API だけで ATTACKS・DEFENDS・SLIDING_RAY・BLOCKS_RAY・KING_RELATION の辺を作る" },
  "処理": [
    "両色について generate_pseudo_legal_moves で利きを列挙し、味方駒以外の升への ATTACKS 辺にする",
    "遠距離（升の距離2以上）の滑り駒の利きを SLIDING_RAY 辺にする",
    "is_square_attacked で味方駒が守られているかを確かめ、守り手を特定して DEFENDS 辺にする",
    "滑り駒ごとに空盤の射線を調べ、最初に当たる駒が射線の先に続くなら BLOCKS_RAY 辺にする",
    "玉の升と8近傍へ利きを持つ駒から玉の駒ノードへ KING_RELATION 辺を作る",
    "辺は種類・始点・終点の順に並べ、同じ辺は1本にまとめる"
  ],
  "引数": {
    "position": "辺の元になる局面（読み取り専用）",
    "graph": "同じ局面から build_position_graph で作ったグラフ（駒ノードの添字を引くために使う）"
  },
  "戻り値": { "edges": "決定的な順序の辺の列。始点・終点は graph の添字" },
  "エラー": {
    "std::invalid_argument": "graph に局面の駒に対応する駒ノードが無い時（同じ局面から作られていない時）"
  },
  "副作用": { "局面・graph": "変更しない" },
  "補足": [
    "規則（利き・遮蔽・成り）は Core の generate_pseudo_legal_moves と is_square_attacked に任せ、GNN 側で再実装しない",
    "駒単位の利き列挙 API は Core に追加せず、局面の盤だけを作り直して守り手を特定する（退けた案は設計書を参照）",
    "関係辺は build_position_graph の既定の出力には含めず、呼び出し側が追加する"
  ]
}
*/
std::vector<GraphEdge> build_relation_edges(const Position& position, const PositionGraph& graph);

} // namespace kadoka::shogi::rin
