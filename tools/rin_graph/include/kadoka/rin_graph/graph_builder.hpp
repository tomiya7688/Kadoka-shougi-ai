#pragma once

#include "kadoka/position.hpp"
#include "kadoka/rin_graph/graph_schema.hpp"

#include <cstddef>

namespace kadoka::shogi::rin {

/* {
  "責務": { "build_position_graph": "Core の Position から決定的な関係グラフを作る" },
  "処理": [
    "升ノード81個を添字順に作る",
    "盤上の駒を升の添字順にノードとして追加する",
    "先手・後手の持駒バケット14個を末尾に追加する",
    "8近傍の ADJACENT 辺を両向きに作る",
    "駒から升への OCCUPIES 辺を作る",
    "手番側の合法な駒打ちだけを持駒バケットから升への HAND_CAN_DROP 辺にする"
  ],
  "引数": { "position": "グラフの元になる局面（読み取り専用）" },
  "戻り値": { "graph": "同じ局面からは常に同じ順序のノードと辺を持つ PositionGraph" },
  "エラー": { "std::invalid_argument": "持駒にできない駒種が手の中に現れた時（Core の不変条件違反）" },
  "副作用": { "局面": "変更しない" },
  "補足": ["合法手は generate_legal_moves の結果だけを使い、規則を再実装しない"]
}
*/
PositionGraph build_position_graph(const Position& position);

/* {
  "責務": { "hand_type_index": "持駒にできる駒種を持駒バケットの列番号（歩0〜飛6）に変換する" },
  "処理": ["歩・香・桂・銀・金・角・飛の並びから駒種を探し、位置を返す"],
  "引数": { "type": "変換する駒種" },
  "戻り値": { "index": "0〜6の列番号" },
  "エラー": { "std::invalid_argument": "駒種が持駒にできない時" }
}
*/
std::size_t hand_type_index(PieceType type);

/* {
  "責務": { "square_node_index": "升の座標から升ノードの添字を求める" },
  "処理": ["file と rank を 0 始まりに直し、rank 優先で並べた添字を返す"],
  "引数": { "square": "対象の升（1..9 の座標）" },
  "戻り値": { "index": "升ノードの添字（0..80）" },
  "エラー": { "std::out_of_range": "升の座標が盤の外の時" }
}
*/
std::size_t square_node_index(Square square);

/* {
  "責務": { "hand_bucket_node_index": "持駒バケットのノード添字を求める" },
  "処理": ["末尾の14個を先手7種・後手7種の順に並べた位置から、所有者と駒種で添字を選ぶ"],
  "引数": {
    "graph": "持駒バケットを含む PositionGraph",
    "color": "持駒の所有者",
    "type": "持駒の駒種（歩〜飛）"
  },
  "戻り値": { "index": "持駒バケットのノード添字" },
  "エラー": {
    "std::invalid_argument": "駒種が持駒にできない時、またはグラフに持駒バケットが無い時"
  }
}
*/
std::size_t hand_bucket_node_index(const PositionGraph& graph, Color color, PieceType type);

} // namespace kadoka::shogi::rin
