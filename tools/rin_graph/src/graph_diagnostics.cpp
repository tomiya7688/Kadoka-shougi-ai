#include "kadoka/rin_graph/graph_diagnostics.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace kadoka::shogi::rin {

namespace {

/* {
  "責務": { "row_distance": "同じ次元の2つのベクトルのユークリッド距離を返す" },
  "処理": ["成分ごとの差の二乗を足し、平方根を取る"],
  "引数": {
    "lhs": "比較するベクトル",
    "rhs": "比較するベクトル（lhs と同じ長さ）"
  },
  "戻り値": { "distance": "ユークリッド距離" },
  "エラー": { "std::invalid_argument": "長さが一致しない時" }
}
*/
double row_distance(const std::vector<float>& lhs, const std::vector<float>& rhs) {
    if (lhs.size() != rhs.size()) {
        throw std::invalid_argument("埋め込みの次元が一致しません");
    }
    double sum = 0.0;
    for (std::size_t h = 0; h < lhs.size(); ++h) {
        const double diff = static_cast<double>(lhs[h]) - static_cast<double>(rhs[h]);
        sum += diff * diff;
    }
    return std::sqrt(sum);
}

} // namespace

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
double embedding_distance(const NodeEmbeddings& lhs, const NodeEmbeddings& rhs) {
    if (lhs.size() != rhs.size()) {
        throw std::invalid_argument("埋め込みのノード数が一致しません");
    }
    if (lhs.empty()) {
        return 0.0;
    }
    double total = 0.0;
    for (std::size_t n = 0; n < lhs.size(); ++n) {
        total += row_distance(lhs[n], rhs[n]);
    }
    return total / static_cast<double>(lhs.size());
}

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
double mean_pairwise_distance(const NodeEmbeddings& embeddings) {
    const std::size_t node_count = embeddings.size();
    if (node_count < 2) {
        return 0.0;
    }
    double total = 0.0;
    std::size_t pairs = 0;
    for (std::size_t i = 0; i < node_count; ++i) {
        for (std::size_t j = i + 1; j < node_count; ++j) {
            total += row_distance(embeddings[i], embeddings[j]);
            ++pairs;
        }
    }
    return total / static_cast<double>(pairs);
}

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
double relation_contribution(const PositionGraph& graph, const RelationalGnnConfig& config, EdgeType relation) {
    const NodeEmbeddings full = RelationalGnn(config).encode(graph);

    RelationalGnnConfig ablated = config;
    ablated.relation_enabled[static_cast<std::size_t>(relation)] = false;
    const NodeEmbeddings without = RelationalGnn(ablated).encode(graph);

    return embedding_distance(full, without);
}

} // namespace kadoka::shogi::rin
