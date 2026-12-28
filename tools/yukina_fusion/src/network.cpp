#include "kadoka/yukina_fusion/network.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <span>
#include <stdexcept>

namespace kadoka::yukina_fusion {

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using Values = std::vector<double>;

/* { "責務": "CNN入力の面数（駒14種x自他2、持駒7種x自他2、手番1）" } */
constexpr std::size_t kPlanes = 43;
/* { "責務": "GNNノード特徴の次元（ノード種3、駒種15、自他2、筋段2、持駒7）" } */
constexpr std::size_t kNodeFeatures = 29;
/* { "責務": "関係の種類の数と、順逆を区別した関係の数" } */
constexpr std::size_t kRelationCount = 5;
constexpr std::size_t kDirectedRelations = kRelationCount * 2;
/* { "責務": "手の元の識別数（盤上の駒14種と持駒7種を区別するための駒種15）と成りの有無" } */
constexpr std::size_t kActionBiases = 15 * 3;

/*
{
  "責務": "重み配列の役割と並び順を表す",
  "補足": ["CNNとGNNの層の重みは固定分の後ろに、層の順で続ける"]
}
*/
enum Slot : std::size_t {
    kStemW,
    kStemB,
    kNodeIn,
    kCnnProj,
    kGnnProj,
    kGateW,
    kGateB,
    kLateW,
    kPositionEmbedding,
    kPolicyFrom,
    kPolicyTo,
    kActionBias,
    kValueW,
    kAttention,
    kGlobalProj,
    kFixedSlots,
};

/*
{
  "責務": "行優先の行列と行ベクトルの積を出力へ加える",
  "引数": { "w": "rows x cols の重み", "x": "長さcolsの入力", "out": "長さrowsの加算先" }
}
*/
void add_matvec(std::span<const double> w, std::span<const double> x, std::span<double> out) {
    const std::size_t cols = x.size();
    for (std::size_t r = 0; r < out.size(); ++r) {
        double sum = 0.0;
        for (std::size_t c = 0; c < cols; ++c)
            sum += w[r * cols + c] * x[c];
        out[r] += sum;
    }
}

/* { "責務": "全要素にReLUを掛ける", "引数": { "values": "更新する値" } } */
void relu(Values& values) {
    for (double& v : values)
        v = std::max(v, 0.0);
}

/*
{
  "責務": "升ごとに連続した81升の特徴へ、3x3の畳み込み（盤外は0）を掛ける",
  "引数": { "input": "81 x in の特徴", "w": "out x 9 x in の重み", "in": "入力次元", "out": "出力次元" },
  "戻り値": { "output": "81 x out の特徴（活性化前）" }
}
*/
Values conv3x3(const Values& input, const Values& w, const std::size_t in, const std::size_t out) {
    Values output(kSquareCount * out, 0.0);
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x < 9; ++x) {
            const std::span<double> target(&output[static_cast<std::size_t>(y * 9 + x) * out], out);
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (y + dy < 0 || y + dy >= 9 || x + dx < 0 || x + dx >= 9)
                        continue;
                    const std::size_t k = static_cast<std::size_t>((dy + 1) * 3 + (dx + 1));
                    add_matvec(
                        std::span<const double>(&w[k * out * in], out * in),
                        std::span<const double>(&input[static_cast<std::size_t>((y + dy) * 9 + x + dx) * in], in),
                        target);
                }
            }
        }
    }
    return output;
}

/*
{
  "責務": "盤面添字を手番側視点へ変換する（後手番なら180度回転。2回掛けると元に戻る）",
  "引数": { "index": "盤面添字", "side": "手番" },
  "戻り値": { "index": "変換後の添字" }
}
*/
std::size_t oriented(const std::size_t index, const Color side) {
    return side == Color::Black ? index : kSquareCount - 1 - index;
}

/*
{
  "責務": "手番側視点のCNN入力面を作る",
  "引数": { "position": "局面" },
  "戻り値": { "planes": "81 x 43 の特徴" }
}
*/
Values board_planes(const Position& position) {
    const Color side = position.side_to_move();
    Values planes(kSquareCount * kPlanes, 0.0);
    for (std::size_t i = 0; i < kSquareCount; ++i) {
        const auto& piece = position.board()[i];
        double* square = &planes[oriented(i, side) * kPlanes];
        if (!piece.empty())
            square[static_cast<std::size_t>(piece.type) - 1 + (piece.color == side ? 0 : 14)] = 1.0;
        for (std::size_t k = 0; k < 7; ++k) {
            const auto type = static_cast<kadoka::shogi::PieceType>(k + 1);
            square[28 + k] = position.hand_count(side, type) / 4.0;
            square[35 + k] = position.hand_count(kadoka::shogi::opposite(side), type) / 4.0;
        }
        square[42] = 1.0;
    }
    return planes;
}

/*
{
  "責務": "関係グラフの1ノードの入力特徴を手番側視点で作る",
  "引数": { "position": "局面", "node": "対象ノード" },
  "戻り値": { "features": "長さ29の特徴" }
}
*/
Values node_features(const Position& position, const GraphNode& node) {
    const Color side = position.side_to_move();
    Values f(kNodeFeatures, 0.0);
    f[static_cast<std::size_t>(node.kind)] = 1.0;
    f[3 + static_cast<std::size_t>(node.piece_type)] = 1.0;
    if (node.kind != NodeKind::Square)
        f[18 + (node.color == side ? 0 : 1)] = 1.0;
    if (node.kind != NodeKind::Hand) {
        const std::size_t square = oriented(node.square, side);
        f[20] = static_cast<double>(square % 9) / 8.0;
        f[21] = static_cast<double>(square / 9) / 8.0;
    } else {
        for (std::size_t k = 0; k < 7; ++k)
            f[22 + k] = position.hand_count(node.color, static_cast<kadoka::shogi::PieceType>(k + 1)) / 4.0;
    }
    return f;
}

/*
{
  "責務": "経過時間をミリ秒で返し、起点を現在へ進める",
  "引数": { "start": "起点（更新する）" },
  "戻り値": { "ms": "経過ミリ秒" }
}
*/
double lap(std::chrono::steady_clock::time_point& start) {
    const auto now = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - start).count();
    start = now;
    return ms;
}

/*
{
  "責務": "softmaxで値を確率へ変換する",
  "引数": { "values": "更新する値（空なら何もしない）" }
}
*/
void softmax(std::span<double> values) {
    if (values.empty())
        return;
    const double peak = *std::max_element(values.begin(), values.end());
    double sum = 0.0;
    for (double& v : values) {
        v = std::exp(v - peak);
        sum += v;
    }
    for (double& v : values)
        v /= sum;
}

} // namespace

/*
{
  "責務": "設定に従いseedから重みを作る",
  "処理": ["大きさを検証する", "固定の順に、入力数の平方根で割った一様乱数の重みを作る"],
  "引数": { "config": "大きさとseed" },
  "エラー": { "std::invalid_argument": "cnn_blocks以外の大きさが0" }
}
*/
YukinaNetwork::YukinaNetwork(const NetworkConfig& config) : config_(config) {
    const std::size_t c = config.cnn_channels;
    const std::size_t g = config.gnn_dim;
    const std::size_t d = config.fused_dim;
    if (c == 0 || g == 0 || d == 0 || config.gnn_layers == 0)
        throw std::invalid_argument("YukinaNetwork: sizes must be positive");
    std::mt19937 rng(config.seed);
    // 標準ライブラリの分布は実装差があるため、乱数値を直接[-1,1)へ写す
    const auto add = [&](const std::size_t size, const std::size_t fan_in) {
        Values w(size);
        const double scale = 1.0 / std::sqrt(static_cast<double>(fan_in));
        for (double& v : w)
            v = (static_cast<double>(rng()) / 2147483648.0 - 1.0) * scale;
        weights_.push_back(std::move(w));
    };
    add(9 * c * kPlanes, 9 * kPlanes);
    add(c, c);
    add(g * kNodeFeatures, 4);
    add(d * c, c);
    add(d * g, g);
    add(d * 2 * d, 2 * d);
    add(d, d);
    add(d * 2 * d, 2 * d);
    add(kSquareCount * d, 1);
    add(d, d);
    add(d, d);
    add(kActionBiases, 1);
    add(3 * d, d);
    add(g, g);
    add(d * g, g);
    for (std::size_t block = 0; block < config.cnn_blocks * 2; ++block)
        add(9 * c * c, 9 * c);
    for (std::size_t layer = 0; layer < config.gnn_layers; ++layer)
        for (std::size_t r = 0; r < kDirectedRelations + 1; ++r)
            add(g * g, g);
}

/*
{
  "責務": "1局面を推論する",
  "処理": [
    "枝の欠損を確かめ、使う方式を決める",
    "必要な枝だけを計算して融合次元へ射影する",
    "方式に従って升ごとの特徴を作る",
    "合法手のPolicyと、全升平均からのWDLを出す"
  ],
  "引数": { "position": "Core局面", "options": "切り替え" },
  "戻り値": { "evaluation": "Policy/WDLと診断値" },
  "エラー": { "std::invalid_argument": "指定の方式に必要な枝が全て欠損している" }
}
*/
Evaluation YukinaNetwork::evaluate(const Position& position, const EvaluationOptions& options) const {
    Evaluation result;
    FusionMode mode = options.mode;
    const bool wants_cnn = mode != FusionMode::GnnOnly;
    const bool wants_gnn = mode != FusionMode::CnnOnly;
    if ((wants_cnn && !options.cnn_available) || (wants_gnn && !options.gnn_available)) {
        if (wants_cnn && wants_gnn && (options.cnn_available || options.gnn_available)) {
            mode = options.cnn_available ? FusionMode::CnnOnly : FusionMode::GnnOnly;
            result.fallback = true;
        } else {
            throw std::invalid_argument("YukinaNetwork: required branch is unavailable");
        }
    }
    result.mode_used = mode;

    const std::size_t c = config_.cnn_channels;
    const std::size_t g = config_.gnn_dim;
    const std::size_t d = config_.fused_dim;
    const Color side = position.side_to_move();
    auto clock = std::chrono::steady_clock::now();

    Values cnn;
    if (mode != FusionMode::GnnOnly) {
        Values h = conv3x3(board_planes(position), weights_[kStemW], kPlanes, c);
        for (std::size_t i = 0; i < h.size(); ++i)
            h[i] += weights_[kStemB][i % c];
        relu(h);
        for (std::size_t block = 0; block < config_.cnn_blocks; ++block) {
            Values y = conv3x3(h, weights_[kFixedSlots + block * 2], c, c);
            relu(y);
            y = conv3x3(y, weights_[kFixedSlots + block * 2 + 1], c, c);
            for (std::size_t i = 0; i < h.size(); ++i)
                h[i] += y[i];
            relu(h);
        }
        cnn.assign(kSquareCount * d, 0.0);
        for (std::size_t s = 0; s < kSquareCount; ++s)
            add_matvec(weights_[kCnnProj], std::span<const double>(&h[s * c], c), std::span<double>(&cnn[s * d], d));
    }
    result.latency.cnn_ms = lap(clock);

    Values gnn;
    if (mode != FusionMode::CnnOnly) {
        const RelationGraph graph = build_relation_graph(position);
        const std::size_t n = graph.nodes.size();
        Values h(n * g, 0.0);
        for (std::size_t i = 0; i < n; ++i)
            add_matvec(weights_[kNodeIn], node_features(position, graph.nodes[i]), std::span<double>(&h[i * g], g));
        relu(h);
        const std::size_t first_layer = kFixedSlots + config_.cnn_blocks * 2;
        for (std::size_t layer = 0; layer < config_.gnn_layers; ++layer) {
            const std::size_t base = first_layer + layer * (kDirectedRelations + 1);
            // 受け手と有向関係ごとに送り手を平均してから、関係の重みを掛ける
            Values sums(n * kDirectedRelations * g, 0.0);
            std::vector<std::size_t> counts(n * kDirectedRelations, 0);
            const auto send = [&](const std::size_t to, const std::size_t from, const std::size_t relation) {
                const std::size_t slot = to * kDirectedRelations + relation;
                for (std::size_t k = 0; k < g; ++k)
                    sums[slot * g + k] += h[from * g + k];
                ++counts[slot];
            };
            for (const RelationEdge& edge : graph.edges) {
                const auto kind = static_cast<std::size_t>(edge.kind);
                if ((options.relation_mask >> kind & 1U) == 0)
                    continue;
                send(edge.to, edge.from, kind);
                send(edge.from, edge.to, kind + kRelationCount);
            }
            Values next(n * g, 0.0);
            for (std::size_t i = 0; i < n; ++i) {
                const std::span<double> out(&next[i * g], g);
                add_matvec(weights_[base], std::span<const double>(&h[i * g], g), out);
                for (std::size_t r = 0; r < kDirectedRelations; ++r) {
                    const std::size_t slot = i * kDirectedRelations + r;
                    if (counts[slot] == 0)
                        continue;
                    for (std::size_t k = 0; k < g; ++k)
                        sums[slot * g + k] /= static_cast<double>(counts[slot]);
                    add_matvec(weights_[base + 1 + r], std::span<const double>(&sums[slot * g], g), out);
                }
            }
            relu(next);
            h = std::move(next);
        }
        gnn.assign(kSquareCount * d, 0.0);
        for (std::size_t s = 0; s < kSquareCount; ++s)
            add_matvec(weights_[kGnnProj], std::span<const double>(&h[s * g], g),
                       std::span<double>(&gnn[oriented(s, side) * d], d));
        if (options.pooling == NonSquarePooling::AttentionGlobal) {
            Values scores(n - kRelationSquareNodeCount, 0.0);
            for (std::size_t i = 0; i < scores.size(); ++i)
                for (std::size_t k = 0; k < g; ++k)
                    scores[i] += weights_[kAttention][k] * h[(i + kRelationSquareNodeCount) * g + k];
            softmax(scores);
            Values pooled(g, 0.0);
            for (std::size_t i = 0; i < scores.size(); ++i)
                for (std::size_t k = 0; k < g; ++k)
                    pooled[k] += scores[i] * h[(i + kRelationSquareNodeCount) * g + k];
            Values global(d, 0.0);
            add_matvec(weights_[kGlobalProj], pooled, global);
            for (std::size_t i = 0; i < gnn.size(); ++i)
                gnn[i] += global[i % d];
        }
    }
    result.latency.gnn_ms = lap(clock);

    if (!cnn.empty() && !gnn.empty()) {
        result.branch_distance.assign(kSquareCount, 0.0);
        for (std::size_t i = 0; i < cnn.size(); ++i) {
            const double diff = cnn[i] - gnn[i];
            result.branch_distance[oriented(i / d, side)] += diff * diff / static_cast<double>(d);
        }
        for (double& v : result.branch_distance)
            v = std::sqrt(v);
    }

    Values features;
    if (mode == FusionMode::CnnOnly) {
        features = std::move(cnn);
    } else if (mode == FusionMode::GnnOnly) {
        features = std::move(gnn);
    } else if (mode == FusionMode::Fusion) {
        auto fused = SquareGatedFusion(d, weights_[kGateW], weights_[kGateB]).fuse(cnn, gnn);
        features = std::move(fused.fused);
        result.gate_mean.assign(kSquareCount, 0.0);
        for (std::size_t s = 0; s < kSquareCount; ++s)
            result.gate_mean[oriented(s, side)] = fused.square_gate_mean[s];
    } else {
        Values pooled(2 * d, 0.0);
        for (std::size_t i = 0; i < cnn.size(); ++i) {
            pooled[i % d] += cnn[i] / static_cast<double>(kSquareCount);
            pooled[d + i % d] += gnn[i] / static_cast<double>(kSquareCount);
        }
        Values joint(d, 0.0);
        add_matvec(weights_[kLateW], pooled, joint);
        relu(joint);
        features = weights_[kPositionEmbedding];
        for (std::size_t i = 0; i < features.size(); ++i)
            features[i] *= joint[i % d];
    }
    result.latency.fusion_ms = lap(clock);

    const auto dot = [&](const Values& w, const std::size_t square) {
        double sum = 0.0;
        for (std::size_t k = 0; k < d; ++k)
            sum += w[k] * features[square * d + k];
        return sum;
    };
    const auto moves = kadoka::shogi::generate_legal_moves(position);
    std::vector<std::pair<std::string, double>> scored;
    scored.reserve(moves.size());
    for (const Move& move : moves) {
        const std::size_t to = oriented(square_node_id(move.to), side);
        const auto type = move.is_drop() ? move.drop_piece : position.at(*move.from).type;
        const std::size_t action = static_cast<std::size_t>(type) * 3 + (move.is_drop() ? 2 : move.promote ? 1 : 0);
        double logit = dot(weights_[kPolicyTo], to) + weights_[kActionBias][action];
        if (!move.is_drop())
            logit += dot(weights_[kPolicyFrom], oriented(square_node_id(*move.from), side));
        scored.emplace_back(kadoka::shogi::move_to_usi(move), logit);
    }
    std::sort(scored.begin(), scored.end());
    Values probabilities;
    probabilities.reserve(scored.size());
    for (const auto& item : scored)
        probabilities.push_back(item.second);
    softmax(probabilities);
    for (std::size_t i = 0; i < scored.size(); ++i)
        result.policy.push_back({std::move(scored[i].first), probabilities[i]});

    Values mean(d, 0.0);
    for (std::size_t i = 0; i < features.size(); ++i)
        mean[i % d] += features[i] / static_cast<double>(kSquareCount);
    Values wdl(3, 0.0);
    add_matvec(weights_[kValueW], mean, wdl);
    softmax(wdl);
    std::copy(wdl.begin(), wdl.end(), result.wdl.begin());
    result.latency.head_ms = lap(clock);
    return result;
}

/*
{
  "責務": "局面の着手を決める",
  "処理": [
    "上限・取消・合法手の有無を確かめる",
    "根を推論し、search_widthが1以上ならPolicy上位の手を子局面で比べる（詰みは勝ち）",
    "取消と評価回数の上限では、そこまでの最良手を返す"
  ],
  "引数": { "position": "Core局面", "request": "着手決定の条件" },
  "戻り値": { "decision": "手・停止理由・trace" },
  "エラー": { "std::invalid_argument": "max_evaluationsが0、または必要な枝が全て欠損" }
}
*/
Decision YukinaNetwork::decide(const Position& position, const DecisionRequest& request) const {
    if (request.max_evaluations == 0)
        throw std::invalid_argument("YukinaNetwork::decide: max_evaluations must be positive");
    Decision decision;
    if (kadoka::shogi::generate_legal_moves(position).empty()) {
        decision.stop_reason = StopReason::NoLegalMoves;
        return decision;
    }
    if (request.stop.stop_requested()) {
        decision.stop_reason = StopReason::Cancelled;
        return decision;
    }
    decision.root = evaluate(position, request.options);
    decision.evaluations = 1;
    std::vector<MoveScore> order = decision.root->policy;
    std::stable_sort(order.begin(), order.end(),
                     [](const MoveScore& a, const MoveScore& b) { return a.probability > b.probability; });
    decision.move = order.front().usi;
    double best = -2.0;
    for (std::size_t i = 0; i < std::min(request.search_width, order.size()); ++i) {
        if (request.stop.stop_requested()) {
            decision.stop_reason = StopReason::Cancelled;
            break;
        }
        const Move move = *kadoka::shogi::move_from_usi(position, order[i].usi);
        const Position child = position.after_move(move);
        double value = 1.0;
        if (kadoka::shogi::adjudicate_terminal_position(child).status ==
            kadoka::shogi::TerminalPositionStatus::Ongoing) {
            if (decision.evaluations >= request.max_evaluations) {
                decision.stop_reason = StopReason::BudgetExhausted;
                break;
            }
            const Evaluation reply = evaluate(child, request.options);
            ++decision.evaluations;
            value = reply.wdl[2] - reply.wdl[0];
        }
        if (value > best) {
            best = value;
            decision.move = order[i].usi;
        }
    }
    return decision;
}

/* { "責務": "構成に使った設定を返す", "戻り値": { "config": "大きさとseed" } } */
const NetworkConfig& YukinaNetwork::config() const noexcept {
    return config_;
}

} // namespace kadoka::yukina_fusion
