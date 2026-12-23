#include "kadoka/lyrical_slime/board_mobilenet.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::lyrical_slime {

namespace {

/*
{
  "責務": {
    "DeterministicRng": "seed から決まる一様乱数を作る。処理系によらず同じ列を返す（splitmix64）"
  },
  "補足": [
    "標準ライブラリの分布関数は処理系で値が変わるため使わない"
  ]
}
*/
class DeterministicRng {
  public:
    /*
    {
      "責務": {
        "DeterministicRng": "乱数の状態を seed で初期化する"
      },
      "引数": {
        "seed": "乱数種"
      }
    }
    */
    explicit DeterministicRng(std::uint64_t seed) : state_(seed) {}

    /*
    {
      "責務": {
        "next_unit": "[-1, 1) の一様な実数を返す"
      },
      "戻り値": "[-1, 1) の実数",
      "副作用": "内部状態を1つ進める"
    }
    */
    float next_unit() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        z ^= z >> 31U;
        // 上位 24 ビットを使い、float で正確に表せる範囲に収める。
        const auto top = static_cast<std::uint32_t>(z >> 40U);
        const float unit = static_cast<float>(top) / static_cast<float>(1U << 24U);
        return unit * 2.0f - 1.0f;
    }

  private:
    std::uint64_t state_;
};

/*
{
  "責務": {
    "require_positive": "設定値が 1 以上であることを検査する"
  },
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す項目名"
  },
  "エラー": "1 未満なら std::invalid_argument を投げる"
}
*/
void require_positive(int value, const char* name) {
    if (value <= 0) {
        throw std::invalid_argument(std::string("BoardMobileNetConfig::") + name + " は 1 以上が必要です");
    }
}

/*
{
  "責務": {
    "check_planes": "入力の大きさが channels × 81 に一致することを検査する"
  },
  "引数": {
    "size": "入力の要素数",
    "channels": "期待するチャンネル数",
    "name": "エラー文に出す引数名"
  },
  "エラー": "一致しなければ std::invalid_argument を投げる"
}
*/
void check_planes(std::size_t size, int channels, const char* name) {
    const auto expected = static_cast<std::size_t>(channels) * static_cast<std::size_t>(kBoardArea);
    if (size != expected) {
        throw std::invalid_argument(std::string(name) + " の大きさが合いません");
    }
}

/*
{
  "責務": {
    "fill_uniform": "重みを Glorot 型の一様乱数で埋め、バイアスは 0 にする"
  },
  "引数": {
    "weight": "埋める重み（大きさは呼び出し側で決めておく）",
    "bias": "0 で埋めるバイアス",
    "bias_count": "バイアスの要素数",
    "fan_in": "1 出力あたりの入力数",
    "rng": "乱数の状態"
  },
  "副作用": "weight と bias を置き換え、rng の状態を進める"
}
*/
void fill_uniform(std::vector<float>& weight, std::vector<float>& bias, std::size_t bias_count, int fan_in,
                  DeterministicRng& rng) {
    const float bound = std::sqrt(6.0f / static_cast<float>(fan_in));
    for (float& value : weight) {
        value = rng.next_unit() * bound;
    }
    bias.assign(bias_count, 0.0f);
}

/*
{
  "責務": {
    "relu6": "値を [0, 6] に切り詰める（inverted residual の活性化）"
  },
  "引数": {
    "value": "入力値"
  },
  "戻り値": "切り詰めた値"
}
*/
float relu6(float value) {
    return std::clamp(value, 0.0f, 6.0f);
}

/*
{
  "責務": {
    "apply_relu6": "配列の全要素に relu6 を掛ける"
  },
  "引数": {
    "values": "書き換える配列"
  },
  "副作用": "values の各要素を書き換える"
}
*/
void apply_relu6(std::vector<float>& values) {
    for (float& value : values) {
        value = relu6(value);
    }
}

/*
{
  "責務": {
    "dense": "全結合層を計算する（y = Wx + b、W は [out][in] 順）"
  },
  "引数": {
    "input": "入力ベクトル",
    "out_size": "出力の要素数",
    "layer_weight": "重み（大きさは out_size × input の要素数）",
    "layer_bias": "バイアス（大きさは out_size）"
  },
  "戻り値": "出力ベクトル",
  "エラー": "大きさが合わなければ std::invalid_argument を投げる"
}
*/
std::vector<float> dense(const std::vector<float>& input, std::size_t out_size, const std::vector<float>& layer_weight,
                         const std::vector<float>& layer_bias) {
    if (layer_weight.size() != out_size * input.size() || layer_bias.size() != out_size) {
        throw std::invalid_argument("全結合層の大きさが合いません");
    }
    std::vector<float> out(out_size, 0.0f);
    for (std::size_t o = 0; o < out_size; ++o) {
        float sum = layer_bias[o];
        for (std::size_t i = 0; i < input.size(); ++i) {
            sum += layer_weight[o * input.size() + i] * input[i];
        }
        out[o] = sum;
    }
    return out;
}

/*
{
  "責務": {
    "check_kernel": "畳み込みのカーネルが正の奇数であることを検査する"
  },
  "引数": {
    "kernel": "検査するカーネルの一辺"
  },
  "エラー": "正の奇数でなければ std::invalid_argument を投げる"
}
*/
void check_kernel(int kernel) {
    if (kernel <= 0 || kernel % 2 == 0) {
        throw std::invalid_argument("カーネルの一辺は正の奇数が必要です");
    }
}

} // namespace

std::vector<float> conv_same(const std::vector<float>& input, int in_channels, int out_channels, int kernel,
                             const std::vector<float>& weight, const std::vector<float>& bias) {
    require_positive(in_channels, "in_channels");
    require_positive(out_channels, "out_channels");
    check_kernel(kernel);
    check_planes(input.size(), in_channels, "input");
    const auto ic_count = static_cast<std::size_t>(in_channels);
    const auto oc_count = static_cast<std::size_t>(out_channels);
    const auto k = static_cast<std::size_t>(kernel);
    if (weight.size() != oc_count * ic_count * k * k || bias.size() != oc_count) {
        throw std::invalid_argument("conv_same の重みかバイアスの大きさが合いません");
    }
    const int pad = kernel / 2;
    std::vector<float> out(oc_count * kBoardArea, 0.0f);
    for (std::size_t oc = 0; oc < oc_count; ++oc) {
        for (int y = 0; y < kBoardSide; ++y) {
            for (int x = 0; x < kBoardSide; ++x) {
                float sum = bias[oc];
                for (std::size_t ic = 0; ic < ic_count; ++ic) {
                    for (int ky = 0; ky < kernel; ++ky) {
                        const int iy = y + ky - pad;
                        if (iy < 0 || iy >= kBoardSide) {
                            continue;
                        }
                        for (int kx = 0; kx < kernel; ++kx) {
                            const int ix = x + kx - pad;
                            if (ix < 0 || ix >= kBoardSide) {
                                continue;
                            }
                            const std::size_t w_index = ((oc * ic_count + ic) * k + static_cast<std::size_t>(ky)) * k +
                                                        static_cast<std::size_t>(kx);
                            const std::size_t in_index =
                                ic * kBoardArea + static_cast<std::size_t>(iy * kBoardSide + ix);
                            sum += weight[w_index] * input[in_index];
                        }
                    }
                }
                out[oc * kBoardArea + static_cast<std::size_t>(y * kBoardSide + x)] = sum;
            }
        }
    }
    return out;
}

std::vector<float> depthwise_conv_same(const std::vector<float>& input, int channels, int kernel,
                                       const std::vector<float>& weight, const std::vector<float>& bias) {
    require_positive(channels, "channels");
    check_kernel(kernel);
    check_planes(input.size(), channels, "input");
    const auto c_count = static_cast<std::size_t>(channels);
    const auto k = static_cast<std::size_t>(kernel);
    if (weight.size() != c_count * k * k || bias.size() != c_count) {
        throw std::invalid_argument("depthwise_conv_same の重みかバイアスの大きさが合いません");
    }
    const int pad = kernel / 2;
    std::vector<float> out(c_count * kBoardArea, 0.0f);
    for (std::size_t c = 0; c < c_count; ++c) {
        for (int y = 0; y < kBoardSide; ++y) {
            for (int x = 0; x < kBoardSide; ++x) {
                float sum = bias[c];
                for (int ky = 0; ky < kernel; ++ky) {
                    const int iy = y + ky - pad;
                    if (iy < 0 || iy >= kBoardSide) {
                        continue;
                    }
                    for (int kx = 0; kx < kernel; ++kx) {
                        const int ix = x + kx - pad;
                        if (ix < 0 || ix >= kBoardSide) {
                            continue;
                        }
                        const std::size_t w_index =
                            (c * k + static_cast<std::size_t>(ky)) * k + static_cast<std::size_t>(kx);
                        const std::size_t in_index = c * kBoardArea + static_cast<std::size_t>(iy * kBoardSide + ix);
                        sum += weight[w_index] * input[in_index];
                    }
                }
                out[c * kBoardArea + static_cast<std::size_t>(y * kBoardSide + x)] = sum;
            }
        }
    }
    return out;
}

BoardMobileNetConfig preset_config(LyricalScale scale, int input_channels) {
    BoardMobileNetConfig config;
    config.input_channels = input_channels;
    switch (scale) {
    case LyricalScale::XS:
        config.width = 16;      // 仮の値 #400
        config.block_count = 2; // 仮の値 #400
        break;
    case LyricalScale::S:
        config.width = 24;      // 仮の値 #400
        config.block_count = 3; // 仮の値 #400
        break;
    case LyricalScale::M:
        config.width = 32;      // 仮の値 #400
        config.block_count = 4; // 仮の値 #400
        break;
    case LyricalScale::L:
        config.width = 40;      // 仮の値 #400
        config.block_count = 5; // 仮の値 #400
        break;
    }
    return config;
}

BoardMobileNet::BoardMobileNet(BoardMobileNetConfig config, std::uint64_t seed) : config_(config) {
    require_positive(config_.input_channels, "input_channels");
    require_positive(config_.width, "width");
    require_positive(config_.block_count, "block_count");
    require_positive(config_.expansion, "expansion");
    require_positive(config_.policy_channels, "policy_channels");
    require_positive(config_.value_hidden, "value_hidden");

    DeterministicRng rng(seed);
    const auto width = static_cast<std::size_t>(config_.width);
    const auto expanded = width * static_cast<std::size_t>(config_.expansion);

    // stem: 3x3 通常畳み込み（入力 → width）
    stem_.weight.assign(width * static_cast<std::size_t>(config_.input_channels) * 9, 0.0f);
    fill_uniform(stem_.weight, stem_.bias, width, config_.input_channels * 9, rng);

    // 各段: 1x1 拡張 → 3x3 depthwise → 1x1 射影
    blocks_.clear();
    blocks_.reserve(static_cast<std::size_t>(config_.block_count));
    for (int b = 0; b < config_.block_count; ++b) {
        InvertedResidual block;
        block.expand.weight.assign(expanded * width, 0.0f);
        fill_uniform(block.expand.weight, block.expand.bias, expanded, config_.width, rng);
        block.depthwise.weight.assign(expanded * 9, 0.0f);
        fill_uniform(block.depthwise.weight, block.depthwise.bias, expanded, 9, rng);
        block.project.weight.assign(width * expanded, 0.0f);
        fill_uniform(block.project.weight, block.project.bias, width, static_cast<int>(expanded), rng);
        blocks_.push_back(std::move(block));
    }

    // Policy Head: 1x1 畳み込み（width → policy_channels、線形）
    policy_.weight.assign(static_cast<std::size_t>(config_.policy_channels) * width, 0.0f);
    fill_uniform(policy_.weight, policy_.bias, static_cast<std::size_t>(config_.policy_channels), config_.width, rng);

    // Value Head: 全結合（width → value_hidden）と全結合（value_hidden → 1）
    const auto hidden = static_cast<std::size_t>(config_.value_hidden);
    value_fc1_.weight.assign(hidden * width, 0.0f);
    fill_uniform(value_fc1_.weight, value_fc1_.bias, hidden, config_.width, rng);
    value_fc2_.weight.assign(hidden, 0.0f);
    fill_uniform(value_fc2_.weight, value_fc2_.bias, 1, config_.value_hidden, rng);
}

PolicyValueOutput BoardMobileNet::forward(const std::vector<float>& planes) const {
    check_planes(planes.size(), config_.input_channels, "planes");
    const auto width = config_.width;

    // stem
    std::vector<float> x = conv_same(planes, config_.input_channels, width, 3, stem_.weight, stem_.bias);
    apply_relu6(x);

    // trunk（9x9 を保つ）
    for (const InvertedResidual& block : blocks_) {
        const int expanded = width * config_.expansion;
        std::vector<float> h = conv_same(x, width, expanded, 1, block.expand.weight, block.expand.bias);
        apply_relu6(h);
        h = depthwise_conv_same(h, expanded, 3, block.depthwise.weight, block.depthwise.bias);
        apply_relu6(h);
        std::vector<float> projected = conv_same(h, expanded, width, 1, block.project.weight, block.project.bias);
        // 入力と出力の形が同じなので残差加算する
        for (std::size_t i = 0; i < projected.size(); ++i) {
            projected[i] += x[i];
        }
        x = std::move(projected);
    }

    PolicyValueOutput result;
    result.policy_logits = conv_same(x, width, config_.policy_channels, 1, policy_.weight, policy_.bias);

    // Value Head: 全マスの平均 → 全結合 → ReLU → 全結合 → tanh
    std::vector<float> pooled(static_cast<std::size_t>(width), 0.0f);
    for (int c = 0; c < width; ++c) {
        float sum = 0.0f;
        for (int i = 0; i < kBoardArea; ++i) {
            sum += x[static_cast<std::size_t>(c) * kBoardArea + static_cast<std::size_t>(i)];
        }
        pooled[static_cast<std::size_t>(c)] = sum / static_cast<float>(kBoardArea);
    }
    std::vector<float> hidden =
        dense(pooled, static_cast<std::size_t>(config_.value_hidden), value_fc1_.weight, value_fc1_.bias);
    for (float& v : hidden) {
        v = std::max(v, 0.0f);
    }
    const std::vector<float> value_out = dense(hidden, 1, value_fc2_.weight, value_fc2_.bias);
    result.value = std::tanh(value_out[0]);
    return result;
}

std::size_t BoardMobileNet::parameter_count() const {
    std::size_t total = stem_.weight.size() + stem_.bias.size();
    for (const InvertedResidual& block : blocks_) {
        total += block.expand.weight.size() + block.expand.bias.size();
        total += block.depthwise.weight.size() + block.depthwise.bias.size();
        total += block.project.weight.size() + block.project.bias.size();
    }
    total += policy_.weight.size() + policy_.bias.size();
    total += value_fc1_.weight.size() + value_fc1_.bias.size();
    total += value_fc2_.weight.size() + value_fc2_.bias.size();
    return total;
}

const BoardMobileNetConfig& BoardMobileNet::config() const {
    return config_;
}

} // namespace kadoka::lyrical_slime
