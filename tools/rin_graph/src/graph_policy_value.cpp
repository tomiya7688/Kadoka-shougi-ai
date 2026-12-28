#include "kadoka/rin_graph/graph_policy_value.hpp"

#include "kadoka/rin_graph/graph_builder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace kadoka::shogi::rin {

namespace {

/* {
  "責務": { "next_weight": "seed から決定的な重みの列を作る" },
  "処理": ["xorshift64 の状態を進め、[-scale, scale) の値を n 個作る"],
  "引数": {
    "count": "作る個数",
    "seed": "乱数の種",
    "scale": "初期化幅"
  },
  "戻り値": { "weights": "長さ count の重み列" },
  "補足": ["relational_gnn.cpp の乱数と同じ式で、標準ライブラリの分布に依存しない"]
}
*/
std::vector<float> next_weights(std::size_t count, std::uint32_t seed, float scale) {
    std::uint64_t state = static_cast<std::uint64_t>(seed) * 0x9E3779B97F4A7C15ULL + 0x2545F4914F6CDD1DULL;
    std::vector<float> weights(count);
    for (float& value : weights) {
        state ^= state << 13U;
        state ^= state >> 7U;
        state ^= state << 17U;
        const double unit = static_cast<double>(state >> 11U) / 9007199254740992.0;
        value = static_cast<float>(unit * 2.0 - 1.0) * scale;
    }
    return weights;
}

/* { "補足": "合法手の特徴量に使う駒打ちの駒種の one-hot の大きさ（歩〜飛）" } */
constexpr std::size_t kDropTypeSlots = kHandTypeCount;

} // namespace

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
GraphPolicyValueHead::GraphPolicyValueHead(std::size_t hidden_dim, std::uint32_t seed, float init_scale)
    : hidden_dim_(hidden_dim) {
    if (hidden_dim_ == 0)
        throw std::invalid_argument("hidden_dim must be positive");
    /* { "補足": "合法手の特徴量は [始点, 終点, 駒打ちの one-hot, 成り] の連結" } */
    move_weight_ = next_weights(2 * hidden_dim_ + kDropTypeSlots + 1, seed, init_scale);
    value_weight_ = next_weights(3 * hidden_dim_, seed + 1U, init_scale);
    attention_weight_ = next_weights(hidden_dim_, seed + 2U, init_scale);
}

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
std::vector<float> GraphPolicyValueHead::score_moves(const PositionGraph& graph, const NodeEmbeddings& embeddings,
                                                     std::span<const Move> moves) const {
    if (embeddings.size() != graph.nodes.size()) {
        throw std::invalid_argument("embedding row count must match the graph node count");
    }
    std::vector<float> logits;
    logits.reserve(moves.size());
    std::vector<float> feature(move_weight_.size(), 0.0F);
    for (const Move& move : moves) {
        std::fill(feature.begin(), feature.end(), 0.0F);
        /* { "補足": "始点: 駒打ちは手番の持駒バケット、通常の手は升ノード" } */
        const std::size_t source = move.is_drop() ? hand_bucket_node_index(graph, graph.side_to_move, move.drop_piece)
                                                  : square_node_index(*move.from);
        const std::size_t target = square_node_index(move.to);
        const std::vector<float>& source_embedding = embeddings[source];
        const std::vector<float>& target_embedding = embeddings[target];
        std::copy(source_embedding.begin(), source_embedding.end(), feature.begin());
        std::copy(target_embedding.begin(), target_embedding.end(),
                  feature.begin() + static_cast<std::ptrdiff_t>(hidden_dim_));
        const std::size_t drop_offset = 2 * hidden_dim_;
        if (move.is_drop()) {
            feature[drop_offset + hand_type_index(move.drop_piece)] = 1.0F;
        }
        if (move.promote) {
            feature[drop_offset + kDropTypeSlots] = 1.0F;
        }
        float logit = 0.0F;
        for (std::size_t i = 0; i < feature.size(); ++i) {
            logit += move_weight_[i] * feature[i];
        }
        logits.push_back(logit);
    }
    return logits;
}

/* {
  "責務": { "value_wdl": "全ノードの平均埋め込みから勝・分・負の確率を返す" },
  "処理": ["全ノードの埋め込みを平均する", "線形層で3クラスに写す", "softmax で確率にする"],
  "引数": { "embeddings": "RelationalGnn::encode の結果（空でないこと）" },
  "戻り値": { "wdl": "先手側から見た勝・分・負の確率（合計1）" },
  "エラー": { "std::invalid_argument": "埋め込みが空の時" },
  "副作用": { "なし": "重みと埋め込みを変更しない" }
}
*/
std::array<float, 3> GraphPolicyValueHead::value_wdl(const NodeEmbeddings& embeddings) const {
    if (embeddings.empty())
        throw std::invalid_argument("embeddings must not be empty");
    std::vector<float> mean(hidden_dim_, 0.0F);
    for (const std::vector<float>& row : embeddings) {
        for (std::size_t h = 0; h < hidden_dim_; ++h) {
            mean[h] += row[h];
        }
    }
    const float count = static_cast<float>(embeddings.size());
    for (float& value : mean) {
        value /= count;
    }
    return classify(mean);
}

/* {
  "責務": { "value_wdl": "指定した pooling で埋め込みをまとめて勝・分・負の確率を返す" },
  "処理": ["Mean は平均の版へ委譲する", "Attention は softmax の重み付き和、SideAware は色ごとの平均の差を作る"],
  "引数": { "graph": "元のグラフ", "embeddings": "埋め込み", "pooling": "まとめ方" },
  "戻り値": { "wdl": "先手側から見た勝・分・負の確率" },
  "エラー": { "std::invalid_argument": "埋め込みが空、または行数がノード数と一致しない時" }
}
*/
std::array<float, 3> GraphPolicyValueHead::value_wdl(const PositionGraph& graph, const NodeEmbeddings& embeddings,
                                                     ValuePooling pooling) const {
    if (embeddings.empty() || embeddings.size() != graph.nodes.size())
        throw std::invalid_argument("embedding row count must match the graph node count");
    if (pooling == ValuePooling::Mean)
        return value_wdl(embeddings);
    std::vector<float> pooled(hidden_dim_, 0.0F);
    if (pooling == ValuePooling::Attention) {
        std::vector<float> scores;
        scores.reserve(embeddings.size());
        for (const std::vector<float>& row : embeddings) {
            float score = 0.0F;
            for (std::size_t h = 0; h < hidden_dim_; ++h)
                score += attention_weight_[h] * row[h];
            scores.push_back(score);
        }
        const float top = *std::max_element(scores.begin(), scores.end());
        float total = 0.0F;
        for (float& score : scores) {
            score = std::exp(score - top);
            total += score;
        }
        for (std::size_t n = 0; n < embeddings.size(); ++n) {
            for (std::size_t h = 0; h < hidden_dim_; ++h)
                pooled[h] += scores[n] / total * embeddings[n][h];
        }
        return classify(pooled);
    }
    /* { "補足": "升ノードは所有者を持たないため、駒と持駒のノードだけを色ごとに平均する" } */
    std::array<std::size_t, 2> counts{};
    std::array<std::vector<float>, 2> sums{std::vector<float>(hidden_dim_, 0.0F),
                                           std::vector<float>(hidden_dim_, 0.0F)};
    for (std::size_t n = 0; n < embeddings.size(); ++n) {
        const GraphNode& node = graph.nodes[n];
        if (node.type == NodeType::Square || (node.type == NodeType::HandBucket && node.count == 0))
            continue;
        const std::size_t side = node.color == Color::Black ? 0U : 1U;
        ++counts[side];
        for (std::size_t h = 0; h < hidden_dim_; ++h)
            sums[side][h] += embeddings[n][h];
    }
    for (std::size_t h = 0; h < hidden_dim_; ++h) {
        const float black = counts[0] == 0 ? 0.0F : sums[0][h] / static_cast<float>(counts[0]);
        const float white = counts[1] == 0 ? 0.0F : sums[1][h] / static_cast<float>(counts[1]);
        pooled[h] = black - white;
    }
    return classify(pooled);
}

/* {
  "責務": { "classify": "まとめたベクトルを WDL の確率にする" },
  "引数": { "pooled": "長さ hidden のベクトル" },
  "戻り値": { "wdl": "勝・分・負の確率" }
}
*/
std::array<float, 3> GraphPolicyValueHead::classify(const std::vector<float>& pooled) const {

    std::array<float, 3> logits{};
    for (std::size_t k = 0; k < 3; ++k) {
        float sum = value_bias_[k];
        for (std::size_t h = 0; h < hidden_dim_; ++h) {
            sum += value_weight_[k * hidden_dim_ + h] * pooled[h];
        }
        logits[k] = sum;
    }

    /* { "補足": "最大値を引いてから指数を取り、オーバーフローを防ぐ" } */
    const float top = *std::max_element(logits.begin(), logits.end());
    float total = 0.0F;
    for (float& logit : logits) {
        logit = std::exp(logit - top);
        total += logit;
    }
    for (float& probability : logits) {
        probability /= total;
    }
    return logits;
}

} // namespace kadoka::shogi::rin
