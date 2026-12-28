#pragma once

#include "kadoka/rin_graph/graph_schema.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::shogi::rin {

/* { "補足": "ノード特徴量の次元。種類(3)+手番色(2)+駒種(15)+筋(9)+段(9)の one-hot と持駒の枚数(1)を連結する。" } */
inline constexpr std::size_t kNodeFeatureDim = 39;

/* { "補足": "ノード埋め込み。外側は PositionGraph::nodes と同じ順、内側は隠れ次元。" } */
using NodeEmbeddings = std::vector<std::vector<float>>;

/* {
  "責務": { "RelationalGnnConfig": "関係別メッセージ伝播の構造と初期化の設定を保持する" },
  "フィールド": {
    "hidden_dim": "隠れ層の次元（初期値は設定化。初期値 16 は仮置きで #403 の実測後に決める）",
    "layers": "メッセージ伝播の層数（初期値 2 は仮置きで #403 の実測後に決める）",
    "seed": "重みの初期化に使う乱数の種",
    "init_scale": "重みを一様分布 [-init_scale, init_scale] で初期化する幅",
    "relation_enabled": "関係の種類ごとに集約へ使うかどうか（ablation 用）"
  },
  "補足": ["既定値は実測前の提案値であり、採用条件の判定に使う値ではない"]
}
*/
struct RelationalGnnConfig {
    std::size_t hidden_dim{16};
    std::size_t layers{2};
    std::uint32_t seed{1};
    float init_scale{0.1F};
    /* { "補足": "先頭3種（Adjacent / Occupies / HandCanDrop）だけ既定で有効にし、Issue #403 の新しい辺は既定で無効にする。" } */
    std::array<bool, kEdgeTypeCount> relation_enabled{true, true, true, false, false, false, false, false};
};

/* {
  "責務": { "build_node_features": "PositionGraph の各ノードを固定次元の特徴量ベクトルにする" },
  "処理": [
    "ノード種類・手番色・駒種・筋・段を one-hot にして連結する",
    "升ノードは筋と段、駒ノードは駒種・色・升、持駒バケットは駒種・色を入れる"
  ],
  "引数": { "graph": "特徴量を作る PositionGraph" },
  "戻り値": { "features": "ノード数 x kNodeFeatureDim の特徴量（ノード順）" }
}
*/
NodeEmbeddings build_node_features(const PositionGraph& graph);

/* {
  "責務": { "RelationalGnn": "関係の種類ごとに重みを持つ有界なメッセージ伝播で升・駒・持駒の埋め込みを作る" },
  "フィールド": {
    "config_": "構造と初期化の設定",
    "layers_": "層ごとの自己重みと関係別の重み"
  },
  "処理": [
    "初期化時に seed から決定的に重みを作る",
    "各層で関係ごとに近傍の平均メッセージを集約し、自己更新と合わせて tanh を通す"
  ],
  "補足": [
    "有効な関係だけを集約する。全関係を無効にすると自己更新だけになる",
    "over-smoothing や寄与の計測は #403 の未実装項目"
  ]
}
*/
class RelationalGnn {
  public:
    /* {
      "責務": { "RelationalGnn": "設定から重みを決定的に初期化する" },
      "処理": ["層ごとに入力次元を決め、自己重みと関係別の重みを seed から生成する"],
      "引数": { "config": "構造と初期化の設定" },
      "エラー": { "std::invalid_argument": "hidden_dim または layers が0の時" }
    }
    */
    explicit RelationalGnn(RelationalGnnConfig config);

    /* {
      "責務": { "encode": "グラフの全ノードの埋め込みを計算する" },
      "処理": ["初期特徴量を作る", "設定された層数だけメッセージ伝播を行う"],
      "引数": { "graph": "埋め込みを計算する PositionGraph" },
      "戻り値": { "embeddings": "ノード数 x hidden_dim の埋め込み" },
      "副作用": { "なし": "重みと入力を変更しない" }
    }
    */
    [[nodiscard]] NodeEmbeddings encode(const PositionGraph& graph) const;

    /* {
      "責務": { "hidden_dim": "埋め込みの隠れ次元を返す" },
      "戻り値": { "dim": "隠れ次元" }
    }
    */
    [[nodiscard]] std::size_t hidden_dim() const noexcept {
        return config_.hidden_dim;
    }

  private:
    /* { "補足": "1層分の重み。行優先の out x in 行列。" } */
    struct Layer {
        std::size_t in_dim{0};
        std::vector<float> self_weight;
        std::array<std::vector<float>, kEdgeTypeCount> relation_weight;
    };

    RelationalGnnConfig config_;
    std::vector<Layer> layers_;
};

} // namespace kadoka::shogi::rin
