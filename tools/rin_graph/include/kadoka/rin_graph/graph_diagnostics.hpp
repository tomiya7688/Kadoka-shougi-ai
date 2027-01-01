#pragma once

#include "kadoka/rin_graph/graph_schema.hpp"
#include "kadoka/rin_graph/relational_gnn.hpp"

namespace kadoka::shogi::rin {

/* {
  "責務": { "embedding_distance": "同じノード順の2つの埋め込みの、ノードごとの距離の平均を返す（メッセージ距離の計測）" },
  "処理": [
    "行ごとにユークリッド距離を求める",
    "全ノードの距離を平均する"
  ],
  "引数": {
    "lhs": "比較する埋め込み（ノード数 x 次元）",
    "rhs": "比較する埋め込み（lhs と同じ形）"
  },
  "戻り値": { "distance": "ノードごとの距離の平均。ノードが0個の時は 0" },
  "エラー": { "std::invalid_argument": "ノード数または次元が一致しない時" },
  "副作用": { "なし": "入力を変更しない" },
  "補足": ["関係の寄与を見る ablation の計測に使う。固定の値は使わず入力から計算する"]
}
*/
double embedding_distance(const NodeEmbeddings& lhs, const NodeEmbeddings& rhs);

/* {
  "責務": { "mean_pairwise_distance": "同じ埋め込みの全ノード対の距離の平均を返す（over-smoothing の指標）" },
  "処理": [
    "ノードの全ての組（i < j）についてユークリッド距離を求める",
    "その平均を返す"
  ],
  "引数": { "embeddings": "ノード数 x 次元の埋め込み" },
  "戻り値": { "distance": "全ノード対の距離の平均。ノードが2個未満の時は 0" },
  "エラー": { "std::invalid_argument": "行ごとの次元が揃っていない時" },
  "副作用": { "なし": "入力を変更しない" },
  "補足": ["層を深くして値が小さくなる時は、ノードの表現が同じ方向へ潰れている可能性を示す"]
}
*/
double mean_pairwise_distance(const NodeEmbeddings& embeddings);

/* {
  "責務": { "relation_contribution": "1種類の関係を無効にした時に埋め込みがどれだけ変わるかを返す（関係別の寄与）" },
  "処理": [
    "設定をそのまま使ってグラフを符号化する",
    "対象の関係だけを無効にした設定で再び符号化する",
    "2つの埋め込みのメッセージ距離を返す"
  ],
  "引数": {
    "graph": "寄与を調べる PositionGraph（読み取り専用）",
    "config": "基準になる RelationalGnn の設定",
    "relation": "無効にして寄与を調べる関係の種類"
  },
  "戻り値": { "contribution": "関係を無効にした時のノードごとの距離の平均。その関係の辺が無い時は 0" },
  "エラー": { "std::invalid_argument": "設定の hidden_dim または layers が 0 の時" },
  "副作用": { "なし": "渡された設定と graph を変更しない" },
  "補足": ["辺が無い関係は伝播に寄与しないため、距離は厳密に 0 になる"]
}
*/
double relation_contribution(const PositionGraph& graph, const RelationalGnnConfig& config, EdgeType relation);

} // namespace kadoka::shogi::rin
