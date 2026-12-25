#pragma once

/*
{
  "責務": "案山子のユキナのGNN枝の入力となる盤面の関係グラフ（升・駒・持駒のノードと、配置・利き・守り・長距離の利き・持駒の打てる升の辺）を、Core局面から純粋関数で構築する",
  "依存": ["kadoka_shogi_core（Position・Color・PieceType・Square）"],
  "補足": [
    "熊のリンのGraphSchema（#403）は main に未着のため、本ファイルのNodeKind・RelationKindは暫定の定義（#404）。#403 のマージ後に共有スキーマへ置き換え、forkしない",
    "学習・推論・対局の実行には依存しない（runner 未着、#404）",
    "利きの規則は Core の is_square_attacked（engine/src/attack.cpp）と同じ。試験で両者の一致を確かめる（#404）"
  ]
}
*/

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace kadoka::yukina_fusion {

/*
{
  "責務": { "kRelationSquareNodeCount": "升ノードの数（81）。升ノードのIDは0から80で、Core の盤面添字（段-1）*9+（筋-1）と一致する" },
  "補足": ["ノード数の内訳は升81・持駒2（黒・白）・駒の数（可変、ID 83以降）"]
}
*/
inline constexpr std::size_t kRelationSquareNodeCount = 81;

/*
{
  "責務": { "kBlackHandNodeId": "先手の持駒ノードのID（81）。持駒ノードは盤面の状態によらず固定IDを持つ（#404）" }
}
*/
inline constexpr std::uint32_t kBlackHandNodeId = 81;

/*
{
  "責務": { "kWhiteHandNodeId": "後手の持駒ノードのID（82）。持駒ノードは盤面の状態によらず固定IDを持つ（#404）" }
}
*/
inline constexpr std::uint32_t kWhiteHandNodeId = 82;

/*
{
  "責務": { "kFirstPieceNodeId": "駒ノードの先頭のID（83）。駒ノードは升の順（ID 0から80）で、盤上の駒ごとに1つずつ割り当てる" }
}
*/
inline constexpr std::uint32_t kFirstPieceNodeId = 83;

/*
{
  "責務": "グラフのノードの種類を表す（暫定。#403 の GraphSchema 未着のため #404）",
  "値": {
    "Square": "升ノード（ID 0から80）",
    "Piece": "盤上の駒ノード（ID 83以降）",
    "Hand": "持駒ノード（ID 81は先手、82は後手）"
  }
}
*/
enum class NodeKind : std::uint8_t {
    Square,
    Piece,
    Hand,
};

/*
{
  "責務": "グラフの辺の種類を表す（暫定。#403 の GraphSchema 未着のため #404）",
  "値": {
    "Occupy": "駒ノードから、その駒が居る升ノードへの辺",
    "Attack": "駒ノードから、一手の利きで届く空または敵の駒の升ノードへの辺（ステップ利き）",
    "Sliding": "駒ノードから、長距離の利き（飛び駒の筋）で届く空または敵の駒の升ノードへの辺",
    "Defense": "駒ノードから、利きで届く味方の駒ノードへの辺（守り）",
    "Hand": "持駒ノードから、空の升ノードへの辺（打てる候補。打ち歩詰め等は未考慮、#404）"
  }
}
*/
enum class RelationKind : std::uint8_t {
    Occupy,
    Attack,
    Sliding,
    Defense,
    Hand,
};

/*
{
  "責務": "グラフの1つのノードの属性を保持する",
  "フィールド": {
    "kind": "ノードの種類",
    "square": "升ノードは自身の升ID、駒ノードは駒の居る升ID、持駒ノードは0",
    "color": "駒ノードは駒の所有者、持駒ノードは持ち主、升ノードは先手（未使用）",
    "piece_type": "駒ノードは駒の種類、それ以外はNone"
  }
}
*/
struct GraphNode {
    NodeKind kind{NodeKind::Square};
    std::uint32_t square{0};
    kadoka::shogi::Color color{kadoka::shogi::Color::Black};
    kadoka::shogi::PieceType piece_type{kadoka::shogi::PieceType::None};
};

/*
{
  "責務": "グラフの1本の有向辺を保持する",
  "フィールド": {
    "kind": "辺の種類",
    "from": "始点のノードID",
    "to": "終点のノードID"
  }
}
*/
struct RelationEdge {
    RelationKind kind{RelationKind::Occupy};
    std::uint32_t from{0};
    std::uint32_t to{0};
};

/*
{
  "責務": "盤面の関係グラフを、ノードの列と辺の列として保持する",
  "フィールド": {
    "nodes": "ノードの列。IDは添字と一致する",
    "edges": "辺の列。構築順（駒の升順、方向の順）に並ぶ"
  },
  "補足": ["同じ局面からは常に同じグラフを得る（決定的）"]
}
*/
struct RelationGraph {
    std::vector<GraphNode> nodes;
    std::vector<RelationEdge> edges;
};

/*
{
  "責務": "升の座標を升ノードのIDへ変換する",
  "処理": ["升が盤内か確かめる", "（段-1）*9+（筋-1）を返す"],
  "引数": { "square": "変換する升（筋・段は1から9）" },
  "戻り値": { "id": "升ノードのID（0から80）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "升が盤外のとき" }
}
*/
[[nodiscard]] std::uint32_t square_node_id(kadoka::shogi::Square square);

/*
{
  "責務": "Core局面から盤面の関係グラフを純粋に構築する（利き・守り・長距離の利き・持駒の打てる升）",
  "処理": [
    "升ノード81個と先手・後手の持駒ノードを固定IDで作る",
    "盤上の駒ごとに駒ノードを作り、その升へ Occupy 辺を張る",
    "駒の種類ごとのステップ利きと飛び筋を、Core と同じ向き規則で辿る",
    "空または敵の升は Attack（ステップ）または Sliding（飛び筋）の辺、味方の駒は Defense の辺にする",
    "飛び筋は最初の駒で止まり、その駒の升を含める",
    "持駒が1枚以上ある色について、空の升へ Hand 辺を張る"
  ],
  "引数": { "position": "関係を求める Core 局面（読み取りのみ）" },
  "戻り値": { "graph": "ノードと辺を含む関係グラフ" },
  "副作用": "なし",
  "エラー": "なし（Core の Position は常に盤内の状態を保つ）",
  "補足": [
    "Hand 辺は打ち歩詰め・二歩・行き所のない駒を考慮しない（合法性の判定は本関数の対象外、#404）",
    "利きは合法性（王手放置など）を考慮しない擬似合法の利きである（#404）"
  ]
}
*/
[[nodiscard]] RelationGraph build_relation_graph(const kadoka::shogi::Position& position);

/*
{
  "責務": "グラフ中の指定した種類の辺の数を数える",
  "処理": ["辺の列を走査し、種類が一致する数を返す"],
  "引数": {
    "graph": "数える対象の関係グラフ",
    "kind": "数える辺の種類"
  },
  "戻り値": { "count": "一致した辺の数" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::size_t count_edges(const RelationGraph& graph, RelationKind kind) noexcept;

/*
{
  "責務": "辺の種類を、ログや telemetry に出す識別名へ変換する",
  "処理": ["種類に対応する英小文字の識別名を返す"],
  "引数": { "kind": "変換する辺の種類" },
  "戻り値": { "name": "occupy・attack・sliding・defense・hand のいずれか" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string_view relation_kind_name(RelationKind kind) noexcept;

} // namespace kadoka::yukina_fusion
