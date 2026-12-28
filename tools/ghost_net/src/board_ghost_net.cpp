#include "kadoka/ghost/board_ghost_net.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::ghost {

namespace {

constexpr std::size_t kSquares = 81;
constexpr int kSide = 9;

/*
{
  "責務": { "SplitMix": "処理系に依存しない決定的な一様乱数を作る" },
  "フィールド": { "state": "内部状態" }
}
*/
struct SplitMix {
    std::uint64_t state;

    /*
    {
      "責務": { "uniform": "[-limit, limit) の一様乱数を返す" },
      "引数": { "limit": "振れ幅" },
      "戻り値": { "value": "乱数" },
      "副作用": "state を進める"
    }
    */
    float uniform(float limit) {
        state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        const float unit = static_cast<float>(z >> 40) / static_cast<float>(1U << 24);
        return (unit * 2.0f - 1.0f) * limit;
    }
};

/*
{
  "責務": { "random_tensor": "fan_in に応じた He 一様初期値の重み列を作る" },
  "引数": { "rng": "乱数", "size": "長さ", "fan_in": "1 出力あたりの入力数" },
  "戻り値": { "values": "重み列" }
}
*/
std::vector<float> random_tensor(SplitMix& rng, std::size_t size, std::size_t fan_in) {
    const float limit = std::sqrt(6.0f / static_cast<float>(std::max<std::size_t>(fan_in, 1)));
    std::vector<float> values(size);
    for (float& v : values) {
        v = rng.uniform(limit);
    }
    return values;
}

/*
{
  "責務": { "random_ghost": "Ghost Module の重みを作る（バイアスは 0）" },
  "引数": { "rng": "乱数", "spec": "形状" },
  "戻り値": { "weights": "重み" }
}
*/
GhostModuleWeights random_ghost(SplitMix& rng, const GhostModuleSpec& spec) {
    const GhostModuleCost cost = ghost_module_cost(spec);
    const std::size_t k2 = static_cast<std::size_t>(spec.cheap_kernel) * spec.cheap_kernel;
    GhostModuleWeights weights;
    weights.primary = random_tensor(rng, static_cast<std::size_t>(cost.primary_params), spec.in_channels);
    weights.cheap = random_tensor(rng, static_cast<std::size_t>(cost.cheap_params), k2);
    weights.primary_bias.assign(cost.intrinsic_channels, 0.0f);
    weights.cheap_bias.assign(cost.ghost_channels, 0.0f);
    return weights;
}

/*
{
  "責務": { "conv_same": "バイアス付きの同サイズ畳み込み（depthwise 指定も可）を 9x9 で計算する" },
  "引数": {
    "input": "入力面",
    "out": "出力チャンネル数",
    "kernel": "一辺",
    "weight": "重み。通常は [out][in][k][k]、depthwise は [out][k][k]",
    "bias": "出力ごとのバイアス",
    "depthwise": "真ならチャンネル独立"
  },
  "戻り値": { "output": "out * 81 の配列" }
}
*/
std::vector<float> conv_same(const std::vector<float>& input, std::size_t out, int kernel,
                             const std::vector<float>& weight, const std::vector<float>& bias, bool depthwise) {
    const std::size_t in = input.size() / kSquares;
    const std::size_t sources = depthwise ? 1 : in;
    const int pad = kernel / 2;
    std::vector<float> output(out * kSquares);
    std::size_t w = 0;
    for (std::size_t o = 0; o < out; ++o) {
        float* target = &output[o * kSquares];
        std::fill(target, target + kSquares, bias[o]);
        for (std::size_t s = 0; s < sources; ++s) {
            const float* plane = &input[(depthwise ? o : s) * kSquares];
            for (int kr = 0; kr < kernel; ++kr) {
                for (int kc = 0; kc < kernel; ++kc) {
                    const float value = weight[w++];
                    const int dr = kr - pad;
                    const int dc = kc - pad;
                    for (int r = std::max(0, -dr); r < std::min(kSide, kSide - dr); ++r) {
                        for (int c = std::max(0, -dc); c < std::min(kSide, kSide - dc); ++c) {
                            target[r * kSide + c] += value * plane[(r + dr) * kSide + c + dc];
                        }
                    }
                }
            }
        }
    }
    return output;
}

/*
{
  "責務": { "relu_in_place": "全要素に ReLU を掛ける" },
  "引数": { "values": "対象の配列" },
  "副作用": "values を書き換える"
}
*/
void relu_in_place(std::vector<float>& values) {
    for (float& v : values) {
        v = std::max(v, 0.0f);
    }
}

/*
{
  "責務": { "channel_means": "チャンネルごとの全マス平均を返す" },
  "引数": { "planes": "面の配列" },
  "戻り値": { "means": "チャンネル数の配列" }
}
*/
std::vector<float> channel_means(const std::vector<float>& planes) {
    std::vector<float> means(planes.size() / kSquares, 0.0f);
    for (std::size_t c = 0; c < means.size(); ++c) {
        for (std::size_t sq = 0; sq < kSquares; ++sq) {
            means[c] += planes[c * kSquares + sq];
        }
        means[c] /= static_cast<float>(kSquares);
    }
    return means;
}

/*
{
  "責務": { "dense": "全結合層を計算する" },
  "引数": { "input": "入力", "weight": "[out][in]", "bias": "out 個" },
  "戻り値": { "output": "out 個" }
}
*/
std::vector<float> dense(const std::vector<float>& input, const std::vector<float>& weight,
                         const std::vector<float>& bias) {
    std::vector<float> output(bias);
    for (std::size_t o = 0; o < output.size(); ++o) {
        for (std::size_t i = 0; i < input.size(); ++i) {
            output[o] += weight[o * input.size() + i] * input[i];
        }
    }
    return output;
}

/*
{
  "責務": { "softmax": "数値的に安定な softmax を返す" },
  "引数": { "logits": "logit の列" },
  "戻り値": { "probabilities": "合計 1 の確率" }
}
*/
std::vector<double> softmax(const std::vector<float>& logits) {
    const float top = *std::max_element(logits.begin(), logits.end());
    std::vector<double> p(logits.size());
    double sum = 0.0;
    for (std::size_t i = 0; i < p.size(); ++i) {
        p[i] = std::exp(static_cast<double>(logits[i]) - top);
        sum += p[i];
    }
    for (double& v : p) {
        v /= sum;
    }
    return p;
}

/*
{
  "責務": { "stage_spec": "設定から 1 段の GhostBottleneck の形状を作る" },
  "引数": { "config": "設定" },
  "戻り値": { "spec": "段の形状" }
}
*/
GhostBottleneckSpec stage_spec(const BoardGhostNetConfig& config) {
    return {config.width, config.expand_channels, config.width, config.ratio, config.cheap_kernel};
}

/*
{
  "責務": { "se_width": "SE の中間幅を返す（最小 1）" },
  "引数": { "config": "SE ありの設定" },
  "戻り値": { "width": "中間幅" }
}
*/
std::size_t se_width(const BoardGhostNetConfig& config) {
    return std::max<std::size_t>(1, config.expand_channels / config.se_reduction);
}

} // namespace

BoardGhostNetConfig yuyuru_config(YuyuruScale scale, std::uint32_t input_channels) {
    BoardGhostNetConfig config;
    config.input_channels = input_channels;
    switch (scale) {
    case YuyuruScale::XS:
        config.version = "yuyuru-xs-v1";
        config.width = 16; // 仮の値 #401
        config.blocks = 2; // 仮の値 #401
        break;
    case YuyuruScale::S:
        break;
    case YuyuruScale::M:
        config.version = "yuyuru-m-v1";
        config.width = 32;       // 仮の値 #401
        config.blocks = 4;       // 仮の値 #401
        config.se_reduction = 4; // 仮の値 #401
        break;
    case YuyuruScale::L:
        config.version = "yuyuru-l-v1";
        config.width = 40;       // 仮の値 #401
        config.blocks = 5;       // 仮の値 #401
        config.se_reduction = 4; // 仮の値 #401
        break;
    }
    config.expand_channels = config.width * 2;
    return config;
}

std::optional<std::string> board_ghost_net_config_error(const BoardGhostNetConfig& config) {
    if (config.input_channels == 0 || config.width == 0 || config.expand_channels == 0 || config.blocks == 0 ||
        config.policy_channels == 0 || config.value_hidden == 0) {
        return std::string("チャンネル数・段数・ヘッド幅は 1 以上にする");
    }
    if (config.spatial_kernel != 0 && config.spatial_kernel != 3 && config.spatial_kernel != 5) {
        return std::string("spatial_kernel は 0、3、5 のいずれかにする");
    }
    BoardGhostChainSpec chain;
    chain.stem_channels = config.width;
    chain.stages.assign(config.blocks, stage_spec(config));
    return board_ghost_chain_spec_error(chain);
}

BoardGhostNet::BoardGhostNet(BoardGhostNetConfig config, std::uint64_t seed) : config_(std::move(config)) {
    if (const auto error = board_ghost_net_config_error(config_)) {
        throw std::invalid_argument(*error);
    }
    SplitMix rng{seed};
    const std::size_t in = config_.input_channels;
    const std::size_t width = config_.width;
    const std::size_t mid = config_.expand_channels;
    stem_ = {random_tensor(rng, width * in * 9, in * 9), std::vector<float>(width, 0.0f)};
    for (std::uint32_t b = 0; b < config_.blocks; ++b) {
        Block block;
        block.expand = random_ghost(rng, {config_.width, config_.expand_channels, config_.ratio, config_.cheap_kernel});
        if (config_.spatial_kernel != 0) {
            const std::size_t k2 = static_cast<std::size_t>(config_.spatial_kernel) * config_.spatial_kernel;
            block.spatial = {random_tensor(rng, mid * k2, k2), std::vector<float>(mid, 0.0f)};
        }
        if (config_.se_reduction != 0) {
            const std::size_t r = se_width(config_);
            block.se_reduce = {random_tensor(rng, r * mid, mid), std::vector<float>(r, 0.0f)};
            block.se_expand = {random_tensor(rng, mid * r, r), std::vector<float>(mid, 0.0f)};
        }
        block.project =
            random_ghost(rng, {config_.expand_channels, config_.width, config_.ratio, config_.cheap_kernel});
        blocks_.push_back(std::move(block));
    }
    policy_ = {random_tensor(rng, config_.policy_channels * width, width),
               std::vector<float>(config_.policy_channels, 0.0f)};
    value_fc1_ = {random_tensor(rng, config_.value_hidden * width, width),
                  std::vector<float>(config_.value_hidden, 0.0f)};
    value_fc2_ = {random_tensor(rng, std::size_t{3} * config_.value_hidden, config_.value_hidden),
                  std::vector<float>(3, 0.0f)};
}

BoardGhostOutput BoardGhostNet::forward(const std::vector<float>& planes, const GhostForwardOptions& options) const {
    if (planes.size() != static_cast<std::size_t>(config_.input_channels) * kSquares) {
        throw std::invalid_argument("planes の長さは input_channels * 81 にする");
    }
    BoardGhostOutput output;
    std::size_t module = 0;
    // Ghost Module を 1 つ実行し、ablation と活性の記録を行う
    const auto run = [&](const GhostModuleSpec& spec, const GhostModuleWeights& weights,
                         const std::vector<float>& input, bool relu) {
        const bool off = options.intrinsic_only || options.ablate_module == module;
        ++module;
        std::vector<float> values = ghost_module_forward(spec, weights, input, off, relu);
        if (options.capture) {
            output.activations.push_back({ghost_module_cost(spec).intrinsic_channels, spec.out_channels, values});
        }
        return values;
    };

    std::vector<float> x = conv_same(planes, config_.width, 3, stem_.weight, stem_.bias, false);
    relu_in_place(x);
    for (const Block& block : blocks_) {
        std::vector<float> h =
            run({config_.width, config_.expand_channels, config_.ratio, config_.cheap_kernel}, block.expand, x, true);
        if (config_.spatial_kernel != 0) {
            h = conv_same(h, config_.expand_channels, static_cast<int>(config_.spatial_kernel), block.spatial.weight,
                          block.spatial.bias, true);
        }
        if (config_.se_reduction != 0) {
            std::vector<float> mid = dense(channel_means(h), block.se_reduce.weight, block.se_reduce.bias);
            relu_in_place(mid);
            const std::vector<float> gate = dense(mid, block.se_expand.weight, block.se_expand.bias);
            for (std::size_t c = 0; c < gate.size(); ++c) {
                // GhostNet の SE は hard sigmoid
                const float g = std::clamp(gate[c] / 6.0f + 0.5f, 0.0f, 1.0f);
                for (std::size_t sq = 0; sq < kSquares; ++sq) {
                    h[c * kSquares + sq] *= g;
                }
            }
        }
        std::vector<float> y =
            run({config_.expand_channels, config_.width, config_.ratio, config_.cheap_kernel}, block.project, h, false);
        for (std::size_t i = 0; i < x.size(); ++i) {
            x[i] += y[i];
        }
    }

    output.policy_logits = conv_same(x, config_.policy_channels, 1, policy_.weight, policy_.bias, false);
    std::vector<float> hidden = dense(channel_means(x), value_fc1_.weight, value_fc1_.bias);
    relu_in_place(hidden);
    const std::vector<double> wdl = softmax(dense(hidden, value_fc2_.weight, value_fc2_.bias));
    for (std::size_t i = 0; i < 3; ++i) {
        output.wdl[i] = static_cast<float>(wdl[i]);
    }
    output.value = output.wdl[0] - output.wdl[2];
    return output;
}

std::vector<std::vector<float>*> BoardGhostNet::tensors() {
    std::vector<std::vector<float>*> list{&stem_.weight, &stem_.bias};
    for (Block& b : blocks_) {
        list.insert(list.end(), {&b.expand.primary, &b.expand.primary_bias, &b.expand.cheap, &b.expand.cheap_bias,
                                 &b.spatial.weight, &b.spatial.bias, &b.se_reduce.weight, &b.se_reduce.bias,
                                 &b.se_expand.weight, &b.se_expand.bias, &b.project.primary, &b.project.primary_bias,
                                 &b.project.cheap, &b.project.cheap_bias});
    }
    list.insert(list.end(), {&policy_.weight, &policy_.bias, &value_fc1_.weight, &value_fc1_.bias, &value_fc2_.weight,
                             &value_fc2_.bias});
    return list;
}

std::vector<float> BoardGhostNet::parameters() const {
    std::vector<float> values;
    // tensors は書き換えない読み出しにだけ使う
    for (const std::vector<float>* tensor : const_cast<BoardGhostNet*>(this)->tensors()) {
        values.insert(values.end(), tensor->begin(), tensor->end());
    }
    return values;
}

void BoardGhostNet::load_parameters(const std::vector<float>& values) {
    const auto list = tensors();
    std::size_t total = 0;
    for (const std::vector<float>* tensor : list) {
        total += tensor->size();
    }
    if (values.size() != total) {
        throw std::invalid_argument("重みの長さがモデルと一致しない");
    }
    auto next = values.begin();
    for (std::vector<float>* tensor : list) {
        std::copy(next, next + static_cast<std::ptrdiff_t>(tensor->size()), tensor->begin());
        next += static_cast<std::ptrdiff_t>(tensor->size());
    }
}

std::uint64_t BoardGhostNet::multiply_accumulates() const {
    const std::uint64_t width = config_.width;
    const std::uint64_t mid = config_.expand_channels;
    std::uint64_t block = ghost_bottleneck_cost(stage_spec(config_)).total_macs;
    block += mid * config_.spatial_kernel * config_.spatial_kernel * kSquares;
    if (config_.se_reduction != 0) {
        block += 2 * mid * se_width(config_) + mid * kSquares;
    }
    return width * config_.input_channels * 9 * kSquares + block * config_.blocks +
           width * config_.policy_channels * kSquares + width * config_.value_hidden +
           std::uint64_t{3} * config_.value_hidden;
}

GhostRedundancyReport ghost_redundancy_diagnostics(const BoardGhostNet& net,
                                                   const std::vector<std::vector<float>>& positions) {
    if (positions.empty()) {
        throw std::invalid_argument("診断には局面が 1 件以上必要");
    }
    const std::size_t module_count = std::size_t{2} * net.config().blocks;
    GhostRedundancyReport report;
    report.modules.resize(module_count);
    std::vector<std::vector<std::vector<double>>> series(module_count);
    std::vector<std::array<double, 4>> energy(module_count); // intrinsic 二乗和・個数・ghost 二乗和・個数

    // full との出力差（policy の全変動距離と value の差の絶対値）
    const auto difference = [](const BoardGhostOutput& full, const BoardGhostOutput& cut) {
        const std::vector<double> p = softmax(full.policy_logits);
        const std::vector<double> q = softmax(cut.policy_logits);
        double tv = 0.0;
        for (std::size_t i = 0; i < p.size(); ++i) {
            tv += std::fabs(p[i] - q[i]);
        }
        return std::pair<double, double>{tv / 2.0, std::fabs(static_cast<double>(full.value) - cut.value)};
    };

    const double count = static_cast<double>(positions.size());
    for (const std::vector<float>& planes : positions) {
        const BoardGhostOutput full = net.forward(planes, {.capture = true});
        const auto whole = difference(full, net.forward(planes, {.intrinsic_only = true}));
        report.policy_contribution += whole.first / count;
        report.value_contribution += whole.second / count;
        for (std::size_t m = 0; m < module_count; ++m) {
            const auto cut = difference(full, net.forward(planes, {.ablate_module = m}));
            report.modules[m].ablation_sensitivity += (cut.first + cut.second) / count;
            const GhostActivation& act = full.activations[m];
            series[m].resize(act.channels);
            for (std::size_t c = 0; c < act.channels; ++c) {
                for (std::size_t sq = 0; sq < kSquares; ++sq) {
                    const double v = act.values[c * kSquares + sq];
                    series[m][c].push_back(v);
                    const std::size_t slot = c < act.intrinsic_channels ? 0 : 2;
                    energy[m][slot] += v * v;
                    energy[m][slot + 1] += 1.0;
                }
            }
        }
    }
    for (std::size_t m = 0; m < module_count; ++m) {
        GhostRedundancyReport::Module& item = report.modules[m];
        item.channel_correlation = mean_abs_channel_correlation(series[m]);
        item.effective_rank = effective_rank(series[m]);
        item.intrinsic_rms = energy[m][1] > 0.0 ? std::sqrt(energy[m][0] / energy[m][1]) : 0.0;
        item.ghost_rms = energy[m][3] > 0.0 ? std::sqrt(energy[m][2] / energy[m][3]) : 0.0;
    }
    return report;
}

} // namespace kadoka::shogi::ghost
