#pragma once

#include "kadoka/position.hpp"
#include "kadoka/rin_graph/graph_schema.hpp"
#include "kadoka/rin_graph/relational_gnn.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kadoka::shogi::rin {

/* {
  "責務": { "ValuePooling": "WDL の頭がノード埋め込みを1本にまとめる方式を表す" },
  "値": {
    "Mean": "全ノードの平均（全ノードから受ける GlobalNode 1段と同じ集約）",
    "Attention": "seed から作る注意ベクトルで重み付けした和",
    "SideAware": "先手の駒・持駒、後手の駒・持駒の平均を引いた差"
  },
  "補足": ["どれを採るかは実測後に決める。既定の Mean は暫定値（#403）"]
}
*/
enum class ValuePooling : std::uint8_t {
    Mean,
    Attention,
    SideAware,
};

/* {
  "責務": { "GraphPolicyValueHead": "ノード埋め込みから合法手ごとの logit と WDL の value を作る" },
  "フィールド": {
    "hidden_dim_": "埋め込みの隠れ次元",
    "move_weight_": "合法手の特徴量に掛ける重み（長さ 2*hidden + 7 + 1）",
    "value_weight_": "WDL の3クラスへ写す行列（3 x hidden の行優先）",
    "value_bias_": "WDL の3クラスのバイアス"
  },
  "処理": [
    "合法手の始点と終点の埋め込み、駒打ちの駒種、成りの有無を連結して内積で logit にする",
    "全ノードの埋め込みの平均を WDL の線形層に通し softmax で確率にする"
  ],
  "補足": [
    "合法手は Core の generate_legal_moves の結果を受け取るだけで、生成や検証はしない",
    "重みの初期値は提案値であり、学習は未実装（#403）"
  ]
}
*/
class GraphPolicyValueHead {
  public:
    /* {
      "責務": { "GraphPolicyValueHead": "隠れ次元と seed から重みを決定的に初期化する" },
      "引数": {
        "hidden_dim": "埋め込みの隠れ次元（RelationalGnn の hidden_dim と一致させる）",
        "seed": "重みの初期化に使う乱数の種",
        "init_scale": "初期化幅"
      },
      "エラー": { "std::invalid_argument": "hidden_dim が0の時" }
    }
    */
    GraphPolicyValueHead(std::size_t hidden_dim, std::uint32_t seed, float init_scale);

    /* {
      "責務": { "score_moves": "合法手の列に対応する logit を渡された順に返す" },
      "処理": [
        "手番の持駒バケットと升の埋め込みから各手の始点・終点のノードを決める",
        "特徴量を連結して内積を取る"
      ],
      "引数": {
        "graph": "埋め込みの元になった PositionGraph",
        "embeddings": "RelationalGnn::encode の結果",
        "moves": "スコアを付ける合法手（順序はそのまま返す）"
      },
      "戻り値": { "logits": "moves と同じ長さの logit。空の合法手では空を返す" },
      "エラー": {
        "std::invalid_argument": "埋め込みの行数がグラフのノード数と一致しない時、または駒打ちの駒種が持駒にできない時"
      },
      "副作用": { "なし": "重みと埋め込みを変更しない" }
    }
    */
    [[nodiscard]] std::vector<float> score_moves(const PositionGraph& graph, const NodeEmbeddings& embeddings,
                                                 std::span<const Move> moves) const;

    /* {
      "責務": { "value_wdl": "全ノードの平均埋め込みから勝・分・負の確率を返す" },
      "処理": ["全ノードの埋め込みを平均する", "線形層で3クラスに写す", "softmax で確率にする"],
      "引数": { "embeddings": "RelationalGnn::encode の結果（空でないこと）" },
      "戻り値": { "wdl": "先手側から見た勝・分・負の確率（合計1）" },
      "エラー": { "std::invalid_argument": "埋め込みが空の時" },
      "副作用": { "なし": "重みと埋め込みを変更しない" }
    }
    */
    [[nodiscard]] std::array<float, 3> value_wdl(const NodeEmbeddings& embeddings) const;

    /* {
      "責務": { "value_wdl": "指定した pooling で埋め込みをまとめて勝・分・負の確率を返す" },
      "処理": ["pooling の方式で1本のベクトルにする", "線形層と softmax で確率にする"],
      "引数": {
        "graph": "埋め込みの元になった PositionGraph（SideAware がノードの色を使う）",
        "embeddings": "RelationalGnn::encode の結果",
        "pooling": "まとめ方"
      },
      "戻り値": { "wdl": "先手側から見た勝・分・負の確率（合計1）" },
      "エラー": { "std::invalid_argument": "埋め込みが空、または行数がノード数と一致しない時" },
      "副作用": { "なし": "重みと埋め込みを変更しない" }
    }
    */
    [[nodiscard]] std::array<float, 3> value_wdl(const PositionGraph& graph, const NodeEmbeddings& embeddings,
                                                 ValuePooling pooling) const;

    /* {
      "責務": { "hidden_dim": "想定する埋め込みの隠れ次元を返す" },
      "戻り値": { "dim": "隠れ次元" }
    }
    */
    [[nodiscard]] std::size_t hidden_dim() const noexcept {
        return hidden_dim_;
    }

  private:
    /* {
      "責務": { "classify": "まとめたベクトルを WDL の確率にする" },
      "引数": { "pooled": "長さ hidden のベクトル" },
      "戻り値": { "wdl": "勝・分・負の確率" }
    }
    */
    [[nodiscard]] std::array<float, 3> classify(const std::vector<float>& pooled) const;

    std::size_t hidden_dim_;
    std::vector<float> attention_weight_;
    std::vector<float> move_weight_;
    std::vector<float> value_weight_;
    std::array<float, 3> value_bias_{0.0F, 0.0F, 0.0F};
};

} // namespace kadoka::shogi::rin
