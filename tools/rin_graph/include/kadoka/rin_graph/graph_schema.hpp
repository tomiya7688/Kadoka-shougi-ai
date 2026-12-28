#pragma once

#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace kadoka::shogi::rin {

/* { "補足": "グラフ表現の版。学習済みモデルとの対応を確認するため、構築結果ごとに記録する。" } */
inline constexpr std::string_view kRinGraphSchemaVersion = "rin_graph_schema_v1";

/* { "補足": "升ノードの数（9x9）。升ノードは常にノード列の先頭81個を占める。" } */
inline constexpr std::size_t kSquareNodeCount = 81;

/* { "補足": "持駒バケットの駒種数（歩・香・桂・銀・金・角・飛）。" } */
inline constexpr std::size_t kHandTypeCount = 7;

/* { "補足": "持駒バケットの数（先手・後手の各7種）。" } */
inline constexpr std::size_t kHandBucketCount = 2 * kHandTypeCount;

/* {
  "責務": { "NodeType": "グラフ上のノードの種類を表す" },
  "処理": ["升・駒・持駒バケットの3種に分ける"],
  "補足": ["GlobalNodeは v0 では含めない"]
}
*/
enum class NodeType : std::uint8_t {
    Square,
    Piece,
    HandBucket,
};

/* {
  "責務": { "EdgeType": "ノード間の関係の種類を表す" },
  "処理": ["Position から導出できる関係だけを列挙する"],
  "補足": [
    "Adjacent / Occupies / HandCanDrop は build_position_graph が作る",
    "Attacks / Defends / SlidingRay / BlocksRay / KingRelation は build_relation_edges が作る（Issue #403）",
    "build_relation_edges が作る辺は既定の build_position_graph には含めない"
  ]
}
*/
enum class EdgeType : std::uint8_t {
    Adjacent,
    Occupies,
    HandCanDrop,
    Attacks,
    Defends,
    SlidingRay,
    BlocksRay,
    KingRelation,
};

/* { "補足": "関係の種類の数。関係ごとの重み・集約の配列の大きさに使う。" } */
inline constexpr std::size_t kEdgeTypeCount = 8;

/* {
  "責務": { "GraphNode": "1つのノードの種類と由来の局面情報を保持する" },
  "フィールド": {
    "type": "ノードの種類",
    "color": "駒または持駒の所有者（升ノードでは未使用で Black）",
    "piece_type": "駒種（升ノードでは None、持駒バケットでは持駒の駒種）",
    "square": "升ノードと駒ノードの升（持駒バケットでは空）",
    "count": "持駒バケットの枚数（他のノードでは0）"
  },
  "処理": ["構築時に局面から作り、以後は変更しない"]
}
*/
struct GraphNode {
    NodeType type{NodeType::Square};
    Color color{Color::Black};
    PieceType piece_type{PieceType::None};
    std::optional<Square> square{};
    std::uint8_t count{0};
};

/* {
  "責務": { "GraphEdge": "有向の関係1本を保持する" },
  "フィールド": {
    "type": "関係の種類",
    "source": "関係の始点ノードの添字",
    "target": "関係の終点ノードの添字"
  },
  "処理": ["ノード添字は PositionGraph::nodes の位置を指す"]
}
*/
struct GraphEdge {
    EdgeType type{EdgeType::Adjacent};
    std::uint32_t source{0};
    std::uint32_t target{0};
};

/* {
  "責務": { "PositionGraph": "1局面から導出した read-only の関係グラフを保持する" },
  "フィールド": {
    "schema_version": "構築に使った版（kRinGraphSchemaVersion）",
    "nodes": "ノード列。先頭81個が升、続いて盤上の駒、末尾14個が持駒バケット（先手7種・後手7種）",
    "edges": "有向辺の列。構築順が固定されている",
    "side_to_move": "局面の手番。HAND_CAN_DROP 辺の始点となる持駒バケットを決める"
  },
  "処理": ["GraphBuilder が作る", "合法手の判定や局面遷移は行わない"],
  "補足": ["Position の正本から派生する表現であり、GNN 側で規則を再実装しない"]
}
*/
struct PositionGraph {
    std::string_view schema_version{kRinGraphSchemaVersion};
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
    Color side_to_move{Color::Black};
};

} // namespace kadoka::shogi::rin
