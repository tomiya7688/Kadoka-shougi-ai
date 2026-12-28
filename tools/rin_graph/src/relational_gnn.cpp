#include "kadoka/rin_graph/relational_gnn.hpp"

#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace kadoka::shogi::rin {

namespace {

/* {
  "責務": { "Xorshift": "重みの初期化に使う決定的な乱数列を提供する" },
  "フィールド": { "state": "内部状態（0にならないよう初期化する）" },
  "処理": ["seed から状態を作り、xorshift64 で次の値を作る"],
  "補足": ["標準ライブラリの分布は実装依存なので使わない"]
}
*/
class Xorshift {
  public:
    /* {
      "責務": { "Xorshift": "seed から乱数列を始める" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit Xorshift(std::uint32_t seed)
        : state_(static_cast<std::uint64_t>(seed) * 0x9E3779B97F4A7C15ULL + 0xD1B54A32D192ED03ULL) {}

    /* {
      "責務": { "next_unit": "[-1, 1) の一様な値を次に返す" },
      "処理": ["xorshift64 で状態を進め、上位53ビットを [0,1) に写してから [-1,1) にする"],
      "戻り値": { "value": "[-1, 1) の値" }
    }
    */
    [[nodiscard]] float next_unit() {
        state_ ^= state_ << 13U;
        state_ ^= state_ >> 7U;
        state_ ^= state_ << 17U;
        const double unit = static_cast<double>(state_ >> 11U) / 9007199254740992.0;
        return static_cast<float>(unit * 2.0 - 1.0);
    }

  private:
    std::uint64_t state_;
};

/* {
  "責務": { "make_weights": "行優先の out x in 行列を決定的な乱数で作る" },
  "処理": ["要素ごとに乱数を引き、init_scale を掛けて格納する"],
  "引数": {
    "rows": "出力次元",
    "cols": "入力次元",
    "rng": "乱数列（呼び出しごとに状態が進む）",
    "scale": "初期化幅"
  },
  "戻り値": { "weights": "rows x cols の行列" }
}
*/
std::vector<float> make_weights(std::size_t rows, std::size_t cols, Xorshift& rng, float scale) {
    std::vector<float> weights(rows * cols);
    for (float& value : weights) {
        value = rng.next_unit() * scale;
    }
    return weights;
}

/* {
  "責務": { "matvec": "行優先行列と列ベクトルの積を返す" },
  "処理": ["行ごとに内積を取る"],
  "引数": {
    "matrix": "rows x cols の行優先行列",
    "rows": "行数",
    "cols": "列数",
    "vector": "長さ cols のベクトル"
  },
  "戻り値": { "result": "長さ rows のベクトル" }
}
*/
std::vector<float> matvec(const std::vector<float>& matrix, std::size_t rows, std::size_t cols,
                          const std::vector<float>& vector) {
    std::vector<float> result(rows, 0.0F);
    for (std::size_t r = 0; r < rows; ++r) {
        float sum = 0.0F;
        for (std::size_t c = 0; c < cols; ++c) {
            sum += matrix[r * cols + c] * vector[c];
        }
        result[r] = sum;
    }
    return result;
}

} // namespace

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
NodeEmbeddings build_node_features(const PositionGraph& graph) {
    /* { "補足": "駒種の one-hot の大きさ（None から Dragon まで 15 種）" } */
    constexpr std::size_t kPieceTypeSlots = 15;
    /* { "補足": "種類(3) + 色(2) + 駒種(15) + 筋(9) + 段(9) + 枚数(1) = 39 になることを確認する" } */
    static_assert(3 + 2 + kPieceTypeSlots + 9 + 9 + 1 == kNodeFeatureDim);

    NodeEmbeddings features(graph.nodes.size(), std::vector<float>(kNodeFeatureDim, 0.0F));
    for (std::size_t n = 0; n < graph.nodes.size(); ++n) {
        const GraphNode& node = graph.nodes[n];
        std::vector<float>& f = features[n];
        /* { "補足": "種類の one-hot（0: 升, 1: 駒, 2: 持駒バケット）" } */
        f[static_cast<std::size_t>(node.type)] = 1.0F;
        /* { "補足": "色の one-hot（先手 3, 後手 4）" } */
        f[3 + static_cast<std::size_t>(node.color)] = 1.0F;
        /* { "補足": "駒種の one-hot（升ノードは None の位置）" } */
        f[5 + static_cast<std::size_t>(node.piece_type)] = 1.0F;
        /* { "補足": "持駒の枚数は歩の最大18枚で割って [0,1] にする" } */
        f[5 + kPieceTypeSlots + 9 + 9] = static_cast<float>(node.count) / 18.0F;
        if (node.square.has_value()) {
            /* { "補足": "筋と段の one-hot（持駒バケットは升を持たないので0のまま）" } */
            f[5 + kPieceTypeSlots + (node.square->file - 1U)] = 1.0F;
            f[5 + kPieceTypeSlots + 9 + (node.square->rank - 1U)] = 1.0F;
        }
    }
    return features;
}

/* {
  "責務": { "RelationalGnn": "設定から重みを決定的に初期化する" },
  "処理": ["層ごとに入力次元を決め、自己重みと関係別の重みを seed から生成する"],
  "引数": { "config": "構造と初期化の設定" },
  "エラー": { "std::invalid_argument": "hidden_dim または layers が0の時" }
}
*/
RelationalGnn::RelationalGnn(RelationalGnnConfig config) : config_(config) {
    if (config_.hidden_dim == 0 || config_.layers == 0) {
        throw std::invalid_argument("hidden_dim and layers must be positive");
    }
    Xorshift rng(config_.seed);
    std::size_t in_dim = kNodeFeatureDim;
    for (std::size_t l = 0; l < config_.layers; ++l) {
        Layer layer;
        layer.in_dim = in_dim;
        layer.self_weight = make_weights(config_.hidden_dim, in_dim, rng, config_.init_scale);
        for (std::size_t r = 0; r < kEdgeTypeCount; ++r) {
            layer.relation_weight[r] = make_weights(config_.hidden_dim, in_dim, rng, config_.init_scale);
        }
        layers_.push_back(std::move(layer));
        in_dim = config_.hidden_dim;
    }
}

/* {
  "責務": { "encode": "グラフの全ノードの埋め込みを計算する" },
  "処理": ["初期特徴量を作る", "設定された層数だけメッセージ伝播を行う"],
  "引数": { "graph": "埋め込みを計算する PositionGraph" },
  "戻り値": { "embeddings": "ノード数 x hidden_dim の埋め込み" },
  "副作用": { "なし": "重みと入力を変更しない" }
}
*/
NodeEmbeddings RelationalGnn::encode(const PositionGraph& graph) const {
    NodeEmbeddings current = build_node_features(graph);
    const std::size_t node_count = graph.nodes.size();

    for (const Layer& layer : layers_) {
        /* { "補足": "関係ごとに、有効な辺の受信数（次数）を数える" } */
        std::array<std::vector<std::uint32_t>, kEdgeTypeCount> in_degree;
        for (auto& degrees : in_degree)
            degrees.assign(node_count, 0U);
        for (const GraphEdge& edge : graph.edges) {
            const auto r = static_cast<std::size_t>(edge.type);
            if (config_.relation_enabled[r])
                ++in_degree[r][edge.target];
        }

        /* { "補足": "自己更新の項から始める" } */
        NodeEmbeddings next(node_count, std::vector<float>(config_.hidden_dim, 0.0F));
        for (std::size_t n = 0; n < node_count; ++n) {
            next[n] = matvec(layer.self_weight, config_.hidden_dim, layer.in_dim, current[n]);
        }

        /* { "補足": "関係ごとに送信側のメッセージ W_r h_u を作り、受信側で次数の平均を足す" } */
        for (std::size_t r = 0; r < kEdgeTypeCount; ++r) {
            if (!config_.relation_enabled[r])
                continue;
            std::vector<std::vector<float>> messages(node_count);
            for (std::size_t n = 0; n < node_count; ++n) {
                messages[n] = matvec(layer.relation_weight[r], config_.hidden_dim, layer.in_dim, current[n]);
            }
            for (const GraphEdge& edge : graph.edges) {
                if (static_cast<std::size_t>(edge.type) != r)
                    continue;
                const float divisor = static_cast<float>(in_degree[r][edge.target]);
                const std::vector<float>& message = messages[edge.source];
                std::vector<float>& target = next[edge.target];
                for (std::size_t h = 0; h < config_.hidden_dim; ++h) {
                    target[h] += message[h] / divisor;
                }
            }
        }

        /* { "補足": "活性化は tanh にして値の範囲を有界にする" } */
        for (std::vector<float>& embedding : next) {
            for (float& value : embedding) {
                value = std::tanh(value);
            }
        }
        current = std::move(next);
    }
    return current;
}

} // namespace kadoka::shogi::rin
