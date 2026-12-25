#include "kadoka/weed/board_convnext.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kadoka::weed {

namespace {

// 盤面の升数（9x9）を size_t で扱うための定数
constexpr std::size_t kSquares = kBoardSquares;
// LayerNorm の分母の下駄（ConvNeXt と同じ値）
constexpr float kLayerNormEps = 1e-6f;
// GRN の正規化の下駄（ConvNeXt V2 の式と同じ役割）
constexpr float kGrnEps = 1e-6f;
// LayerScale の初期値（仮の値 #398。ConvNeXt の 1e-6 は深い学習前提のため v0 では大きくした）
constexpr float kLayerScaleInit = 0.1f;
// Policy head の 1x1 conv の出力チャネル数（ConvNeXt 系の既定ではなく v0 の仮の値 #398）
constexpr std::size_t kPolicyChannels = 2;
// 盤面 trunk の stem の辺の大きさ（3x3 same conv）
constexpr std::size_t kStemKernel = 3;
// 1/sqrt(2)（GELU の erf の係数）
constexpr float kInvSqrt2 = 0.70710678118654752f;

/*
{
  "責務": {
    "check": "条件が false なら std::invalid_argument を投げる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: false なら例外を投げる"
  ],
  "引数": {
    "condition": "検査する条件",
    "message": "失敗理由"
  },
  "戻り値": "なし"
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::invalid_argument(message);
}

/*
{
  "責務": {
    "Rng": "重みの初期化に使う決定的な乱数（splitmix64）を提供する"
  },
  "処理": [
    "1: 内部状態を更新する",
    "2: 0 以上 1 未満の一様乱数を返す"
  ],
  "引数": {
    "seed": "乱数の種"
  },
  "戻り値": "一様乱数"
}
*/
class Rng {
  public:
    explicit Rng(const uint64_t seed) : state_(seed) {}

    /*
    {
      "責務": {
        "next_unit": "0 以上 1 未満の一様乱数を返す"
      },
      "処理": [
        "1: splitmix64 で状態を進める",
        "2: 上位 53 ビットを [0,1) に変換する"
      ],
      "引数": {},
      "戻り値": "一様乱数"
    }
    */
    double next_unit() {
        state_ += 0x9E3779B97F4A7C15ULL;
        uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
    }

  private:
    uint64_t state_;
};

/*
{
  "責務": {
    "uniform_vector": "[-bound, bound] の一様乱数で埋めた配列を作る"
  },
  "処理": [
    "1: n 個の要素を乱数で埋める"
  ],
  "引数": {
    "rng": "乱数の源",
    "n": "要素数",
    "bound": "絶対値の上限"
  },
  "戻り値": "初期化した配列"
}
*/
std::vector<float> uniform_vector(Rng& rng, const std::size_t n, const float bound) {
    std::vector<float> values(n);
    for (auto& v : values)
        v = static_cast<float>((2.0 * rng.next_unit() - 1.0) * bound);
    return values;
}

/*
{
  "責務": {
    "gelu": "GELU（erf 版）を適用する"
  },
  "処理": [
    "1: 0.5 x (1 + erf(x / sqrt 2)) を返す"
  ],
  "引数": {
    "x": "入力"
  },
  "戻り値": "GELU の値"
}
*/
float gelu(const float x) {
    return 0.5f * x * (1.0f + std::erf(x * kInvSqrt2));
}

/*
{
  "責務": {
    "softmax": "配列の softmax を求める（最大値を引いて数値を安定させる）"
  },
  "処理": [
    "1: 最大値を求める",
    "2: 指数を取って和で割る"
  ],
  "引数": {
    "logits": "logits"
  },
  "戻り値": "確率（和は 1）"
}
*/
std::vector<float> softmax(const std::vector<float>& logits) {
    float max_value = logits.front();
    for (const float v : logits)
        max_value = std::max(max_value, v);
    std::vector<float> probs(logits.size());
    float sum = 0.0f;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        probs[i] = std::exp(logits[i] - max_value);
        sum += probs[i];
    }
    for (auto& p : probs)
        p /= sum;
    return probs;
}

/*
{
  "責務": {
    "policy_features_size": "Policy head の全結合への入力の大きさ（2 x 81）を返す"
  },
  "処理": [
    "1: 1x1 conv の出力チャネル数と盤面の升数を掛ける"
  ],
  "引数": {},
  "戻り値": "全結合への入力の大きさ"
}
*/
constexpr std::size_t policy_features_size() {
    return kPolicyChannels * kSquares;
}

/*
{
  "責務": {
    "block_params_count": "1 block のパラメータ数を求める"
  },
  "処理": [
    "1: depthwise・LayerNorm・pointwise 2 本を数える",
    "2: GRN と LayerScale は使う時だけ数える"
  ],
  "引数": {
    "spec": "検査済みの構成"
  },
  "戻り値": "block のパラメータ数"
}
*/
std::size_t block_params_count(const BoardConvNeXtSpec& spec) {
    const std::size_t c = spec.channels;
    const std::size_t r = static_cast<std::size_t>(spec.channels) * spec.expansion_ratio;
    const std::size_t k = spec.kernel_size;
    std::size_t total = c * k * k + c; // depthwise
    total += 2 * c;                    // LayerNorm
    total += r * c + r;                // pointwise 展開
    if (spec.use_grn)
        total += 2 * r; // GRN
    total += c * r + c; // pointwise 射影
    if (spec.use_layer_scale)
        total += c; // LayerScale
    return total;
}

} // namespace

/*
{
  "責務": {
    "depthwise_same_conv": "チャネルごとに k x k のカーネルを zero padding（same）で畳み込む"
  },
  "処理": [
    "1: 各チャネルの各升について、k x k の範囲のうち盤内の升だけを重みと掛けて足す",
    "2: バイアスを足す"
  ],
  "引数": {
    "input": "入力（C x 81、CHW）",
    "weight": "重み（[C][k*k]）",
    "bias": "バイアス（[C]）",
    "channels": "チャネル数 C",
    "kernel_size": "カーネルの一辺 k（奇数）"
  },
  "戻り値": "出力（C x 81、CHW）"
}
*/
std::vector<float> depthwise_same_conv(const std::vector<float>& input, const std::vector<float>& weight,
                                       const std::vector<float>& bias, const std::size_t channels,
                                       const std::size_t kernel_size) {
    check(input.size() == channels * kSquares, "depthwise の入力の大きさが一致しません");
    check(weight.size() == channels * kernel_size * kernel_size, "depthwise の重みの大きさが一致しません");
    check(bias.size() == channels, "depthwise のバイアスの大きさが一致しません");
    const int pad = static_cast<int>(kernel_size / 2);
    const int k = static_cast<int>(kernel_size);
    std::vector<float> output(channels * kSquares, 0.0f);
    for (std::size_t ch = 0; ch < channels; ++ch) {
        for (int py = 0; py < static_cast<int>(kBoardSide); ++py) {
            for (int px = 0; px < static_cast<int>(kBoardSide); ++px) {
                float acc = bias[ch];
                for (int ky = 0; ky < k; ++ky) {
                    for (int kx = 0; kx < k; ++kx) {
                        const int iy = py + ky - pad;
                        const int ix = px + kx - pad;
                        if (iy < 0 || iy >= static_cast<int>(kBoardSide) || ix < 0 ||
                            ix >= static_cast<int>(kBoardSide))
                            continue;
                        acc += weight[ch * kernel_size * kernel_size + static_cast<std::size_t>(ky) * kernel_size +
                                      static_cast<std::size_t>(kx)] *
                               input[ch * kSquares + static_cast<std::size_t>(iy) * kBoardSide +
                                     static_cast<std::size_t>(ix)];
                    }
                }
                output[ch * kSquares + static_cast<std::size_t>(py) * kBoardSide + static_cast<std::size_t>(px)] = acc;
            }
        }
    }
    return output;
}

BoardConvNeXtSpec make_weed_spec(const WeedScale scale, const uint32_t input_planes, const uint32_t policy_size) {
    BoardConvNeXtSpec spec;
    spec.input_planes = input_planes;
    spec.policy_size = policy_size;
    switch (scale) {
    case WeedScale::kS:
        spec.channels = 96;
        spec.blocks = 8;
        break;
    case WeedScale::kM:
        spec.channels = 128;
        spec.blocks = 12;
        break;
    case WeedScale::kL:
        spec.channels = 192;
        spec.blocks = 16;
        break;
    case WeedScale::kXL:
        spec.channels = 256;
        spec.blocks = 20;
        break;
    }
    return spec;
}

void validate_spec(const BoardConvNeXtSpec& spec) {
    check(spec.input_planes > 0, "input_planes は 1 以上である必要があります");
    check(spec.channels > 0, "channels は 1 以上である必要があります");
    check(spec.blocks > 0, "blocks は 1 以上である必要があります");
    check(spec.expansion_ratio > 0, "expansion_ratio は 1 以上である必要があります");
    check(spec.policy_size > 0, "policy_size は 1 以上である必要があります");
    check(spec.kernel_size == 3 || spec.kernel_size == 5 || spec.kernel_size == 7,
          "kernel_size は 3・5・7 のいずれかである必要があります");
    check(spec.downsample == DownsampleMode::kNone, "v0 は downsample が NONE のみ対応します");
}

std::size_t count_parameters(const BoardConvNeXtSpec& spec) {
    validate_spec(spec);
    const std::size_t c = spec.channels;
    const std::size_t planes = spec.input_planes;
    std::size_t total = c * planes * kStemKernel * kStemKernel + c; // stem
    total += static_cast<std::size_t>(spec.blocks) * block_params_count(spec);
    total += kPolicyChannels * c + kPolicyChannels;                                                  // Policy 1x1 conv
    total += static_cast<std::size_t>(spec.policy_size) * policy_features_size() + spec.policy_size; // Policy 全結合
    total += kWdlClasses * c + kWdlClasses;                                                          // Value 全結合
    return total;
}

std::size_t estimate_inference_macs(const BoardConvNeXtSpec& spec) {
    validate_spec(spec);
    const std::size_t c = spec.channels;
    const std::size_t r = static_cast<std::size_t>(spec.channels) * spec.expansion_ratio;
    const std::size_t k = spec.kernel_size;
    std::size_t per_square = c * spec.input_planes * kStemKernel * kStemKernel;
    per_square += static_cast<std::size_t>(spec.blocks) * (c * k * k + 2 * r * c);
    per_square += kPolicyChannels * c;
    std::size_t total = per_square * kSquares;
    total += static_cast<std::size_t>(spec.policy_size) * policy_features_size();
    total += kWdlClasses * c;
    return total;
}

std::uint32_t find_channels_for_param_budget(const BoardConvNeXtSpec& base, const std::size_t target_params) {
    validate_spec(base);
    check(target_params > 0, "target_params は 1 以上である必要があります");
    // channels の探索上限（仮の値 #398。S/M/L/XL の最大 256 を超える範囲を見る）
    constexpr std::uint32_t kMaxSearchChannels = 1024;
    std::uint32_t best_channels = 1;
    std::size_t best_gap = 0;
    std::size_t best_params = 0;
    for (std::uint32_t c = 1; c <= kMaxSearchChannels; ++c) {
        BoardConvNeXtSpec candidate = base;
        candidate.channels = c;
        const std::size_t params = count_parameters(candidate);
        const std::size_t gap = params > target_params ? params - target_params : target_params - params;
        // 厳密な比較のため、同点のときは先に見つかった（小さい）channels を残す
        if (c == 1 || gap < best_gap) {
            best_channels = c;
            best_gap = gap;
            best_params = params;
        }
    }
    check(!(best_channels == kMaxSearchChannels && best_params < target_params),
          "目標のパラメータ数は探索上限の channels でも届きません");
    return best_channels;
}

BoardConvNeXtModel::BoardConvNeXtModel(const BoardConvNeXtSpec& spec, const uint32_t seed) : spec_(spec) {
    validate_spec(spec_);
    Rng rng(seed);
    const std::size_t c = spec_.channels;
    const std::size_t planes = spec_.input_planes;
    const std::size_t r = static_cast<std::size_t>(spec_.channels) * spec_.expansion_ratio;
    const std::size_t k = spec_.kernel_size;
    const std::size_t policy = spec_.policy_size;

    // stem の 3x3 same conv（入力 planes -> C）
    stem_weight_ =
        uniform_vector(rng, c * planes * kStemKernel * kStemKernel, 1.0f / std::sqrt(static_cast<float>(planes * 9)));
    stem_bias_.assign(c, 0.0f);

    blocks_.resize(spec_.blocks);
    for (auto& bp : blocks_) {
        bp.dw_weight = uniform_vector(rng, c * k * k, 1.0f / std::sqrt(static_cast<float>(k * k)));
        bp.dw_bias.assign(c, 0.0f);
        bp.ln_gamma.assign(c, 1.0f);
        bp.ln_beta.assign(c, 0.0f);
        bp.pw1_weight = uniform_vector(rng, r * c, 1.0f / std::sqrt(static_cast<float>(c)));
        bp.pw1_bias.assign(r, 0.0f);
        // GRN は ConvNeXt V2 と同じく 0 で初期化し、初期状態では恒等に近くする
        if (spec_.use_grn) {
            bp.grn_gamma.assign(r, 0.0f);
            bp.grn_beta.assign(r, 0.0f);
        }
        bp.pw2_weight = uniform_vector(rng, c * r, 1.0f / std::sqrt(static_cast<float>(r)));
        bp.pw2_bias.assign(c, 0.0f);
        if (spec_.use_layer_scale)
            bp.layer_scale.assign(c, kLayerScaleInit); // 仮の値 #398
    }

    // Policy head: 1x1 conv（凍結）と全結合（学習対象）
    policy_.conv_weight = uniform_vector(rng, kPolicyChannels * c, 1.0f / std::sqrt(static_cast<float>(c)));
    policy_.conv_bias.assign(kPolicyChannels, 0.0f);
    policy_.fc_weight = uniform_vector(rng, policy * policy_features_size(),
                                       1.0f / std::sqrt(static_cast<float>(policy_features_size())));
    policy_.fc_bias.assign(policy, 0.0f);

    // Value head: 全結合（学習対象）
    value_.fc_weight = uniform_vector(rng, kWdlClasses * c, 1.0f / std::sqrt(static_cast<float>(c)));
    value_.fc_bias.assign(kWdlClasses, 0.0f);
}

std::vector<float> BoardConvNeXtModel::trunk(const std::vector<float>& planes) const {
    const std::size_t c = spec_.channels;
    const std::size_t in_planes = spec_.input_planes;
    check(planes.size() == in_planes * kSquares, "入力 planes の大きさが spec と一致しません");

    // stem: 3x3 same conv（zero padding）
    std::vector<float> x(c * kSquares, 0.0f);
    for (std::size_t co = 0; co < c; ++co) {
        for (int py = 0; py < static_cast<int>(kBoardSide); ++py) {
            for (int px = 0; px < static_cast<int>(kBoardSide); ++px) {
                float acc = stem_bias_[co];
                for (std::size_t ci = 0; ci < in_planes; ++ci) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int iy = py + dy;
                            const int ix = px + dx;
                            if (iy < 0 || iy >= static_cast<int>(kBoardSide) || ix < 0 ||
                                ix >= static_cast<int>(kBoardSide))
                                continue;
                            const std::size_t w_index =
                                ((co * in_planes + ci) * kStemKernel + static_cast<std::size_t>(dy + 1)) * kStemKernel +
                                static_cast<std::size_t>(dx + 1);
                            acc += stem_weight_[w_index] *
                                   planes[ci * kSquares + static_cast<std::size_t>(iy) * kBoardSide +
                                          static_cast<std::size_t>(ix)];
                        }
                    }
                }
                x[co * kSquares + static_cast<std::size_t>(py) * kBoardSide + static_cast<std::size_t>(px)] = acc;
            }
        }
    }

    // BoardConvNeXt block を順に当てる（盤面は縮小しない）
    for (const auto& bp : blocks_) {
        const std::size_t r = static_cast<std::size_t>(spec_.channels) * spec_.expansion_ratio;
        const std::size_t k = spec_.kernel_size;
        const int pad = static_cast<int>(k / 2);

        // 1. depthwise conv（k x k、zero padding の same）
        const std::vector<float> y = depthwise_same_conv(x, bp.dw_weight, bp.dw_bias, c, k);

        // 2. LayerNorm（各升のチャネル方向）
        std::vector<float> u(c * kSquares, 0.0f);
        for (std::size_t p = 0; p < kSquares; ++p) {
            float mean = 0.0f;
            for (std::size_t ch = 0; ch < c; ++ch)
                mean += y[ch * kSquares + p];
            mean /= static_cast<float>(c);
            float var = 0.0f;
            for (std::size_t ch = 0; ch < c; ++ch) {
                const float d = y[ch * kSquares + p] - mean;
                var += d * d;
            }
            var /= static_cast<float>(c);
            const float inv = 1.0f / std::sqrt(var + kLayerNormEps);
            for (std::size_t ch = 0; ch < c; ++ch)
                u[ch * kSquares + p] = (y[ch * kSquares + p] - mean) * inv * bp.ln_gamma[ch] + bp.ln_beta[ch];
        }

        // 3. pointwise 展開（C -> rC）と GELU
        std::vector<float> z(r * kSquares, 0.0f);
        for (std::size_t j = 0; j < r; ++j) {
            for (std::size_t p = 0; p < kSquares; ++p) {
                float acc = bp.pw1_bias[j];
                for (std::size_t i = 0; i < c; ++i)
                    acc += bp.pw1_weight[j * c + i] * u[i * kSquares + p];
                z[j * kSquares + p] = gelu(acc);
            }
        }

        // 4. GRN（ConvNeXt V2 の式: gamma * (x * Nx) + beta + x）
        if (spec_.use_grn) {
            std::vector<float> gx(r, 0.0f);
            float mean_gx = 0.0f;
            for (std::size_t j = 0; j < r; ++j) {
                float sq = 0.0f;
                for (std::size_t p = 0; p < kSquares; ++p)
                    sq += z[j * kSquares + p] * z[j * kSquares + p];
                gx[j] = std::sqrt(sq);
                mean_gx += gx[j];
            }
            mean_gx /= static_cast<float>(r);
            for (std::size_t j = 0; j < r; ++j) {
                const float nx = gx[j] / (mean_gx + kGrnEps);
                for (std::size_t p = 0; p < kSquares; ++p) {
                    const float v = z[j * kSquares + p];
                    z[j * kSquares + p] = bp.grn_gamma[j] * (v * nx) + bp.grn_beta[j] + v;
                }
            }
        }

        // 5. pointwise 射影（rC -> C）と LayerScale と残差
        std::vector<float> next = x;
        for (std::size_t ch = 0; ch < c; ++ch) {
            for (std::size_t p = 0; p < kSquares; ++p) {
                float acc = bp.pw2_bias[ch];
                for (std::size_t j = 0; j < r; ++j)
                    acc += bp.pw2_weight[ch * r + j] * z[j * kSquares + p];
                if (spec_.use_layer_scale)
                    acc *= bp.layer_scale[ch];
                next[ch * kSquares + p] += acc;
            }
        }
        x = std::move(next);
    }
    return x;
}

std::vector<float> BoardConvNeXtModel::policy_features(const std::vector<float>& trunk_out) const {
    const std::size_t c = spec_.channels;
    check(trunk_out.size() == c * kSquares, "trunk の出力の大きさが spec と一致しません");
    std::vector<float> features(policy_features_size(), 0.0f);
    for (std::size_t o = 0; o < kPolicyChannels; ++o) {
        for (std::size_t p = 0; p < kSquares; ++p) {
            float acc = policy_.conv_bias[o];
            for (std::size_t ch = 0; ch < c; ++ch)
                acc += policy_.conv_weight[o * c + ch] * trunk_out[ch * kSquares + p];
            features[o * kSquares + p] = gelu(acc);
        }
    }
    return features;
}

std::vector<float> BoardConvNeXtModel::value_pooled(const std::vector<float>& trunk_out) const {
    const std::size_t c = spec_.channels;
    check(trunk_out.size() == c * kSquares, "trunk の出力の大きさが spec と一致しません");
    std::vector<float> pooled(c, 0.0f);
    for (std::size_t ch = 0; ch < c; ++ch) {
        float sum = 0.0f;
        for (std::size_t p = 0; p < kSquares; ++p)
            sum += trunk_out[ch * kSquares + p];
        pooled[ch] = sum / static_cast<float>(kSquares);
    }
    return pooled;
}

PolicyValueOutput BoardConvNeXtModel::infer(const std::vector<float>& planes) const {
    const std::size_t c = spec_.channels;
    const std::size_t policy = spec_.policy_size;
    const std::vector<float> trunk_out = trunk(planes);
    const std::vector<float> features = policy_features(trunk_out);
    const std::vector<float> pooled = value_pooled(trunk_out);

    PolicyValueOutput output;
    output.policy_logits.resize(policy);
    for (std::size_t i = 0; i < policy; ++i) {
        float acc = policy_.fc_bias[i];
        for (std::size_t j = 0; j < features.size(); ++j)
            acc += policy_.fc_weight[i * features.size() + j] * features[j];
        output.policy_logits[i] = acc;
    }

    std::vector<float> wdl(kWdlClasses);
    for (std::size_t k = 0; k < kWdlClasses; ++k) {
        float acc = value_.fc_bias[k];
        for (std::size_t ch = 0; ch < c; ++ch)
            acc += value_.fc_weight[k * c + ch] * pooled[ch];
        output.wdl_logits[k] = acc;
        wdl[k] = acc;
    }
    const std::vector<float> probs = softmax(wdl);
    for (std::size_t k = 0; k < kWdlClasses; ++k)
        output.wdl_probs[k] = probs[k];
    return output;
}

std::size_t BoardConvNeXtModel::parameter_count() const {
    std::size_t total = stem_weight_.size() + stem_bias_.size();
    for (const auto& bp : blocks_) {
        total += bp.dw_weight.size() + bp.dw_bias.size() + bp.ln_gamma.size() + bp.ln_beta.size();
        total += bp.pw1_weight.size() + bp.pw1_bias.size() + bp.grn_gamma.size() + bp.grn_beta.size();
        total += bp.pw2_weight.size() + bp.pw2_bias.size() + bp.layer_scale.size();
    }
    total += policy_.conv_weight.size() + policy_.conv_bias.size();
    total += policy_.fc_weight.size() + policy_.fc_bias.size();
    total += value_.fc_weight.size() + value_.fc_bias.size();
    return total;
}

const BoardConvNeXtSpec& BoardConvNeXtModel::spec() const {
    return spec_;
}

PolicyHead& BoardConvNeXtModel::policy_head() {
    return policy_;
}

ValueHead& BoardConvNeXtModel::value_head() {
    return value_;
}

const PolicyHead& BoardConvNeXtModel::policy_head() const {
    return policy_;
}

const ValueHead& BoardConvNeXtModel::value_head() const {
    return value_;
}

std::vector<float> BoardConvNeXtModel::trunk_weights() const {
    std::vector<float> all;
    all.insert(all.end(), stem_weight_.begin(), stem_weight_.end());
    all.insert(all.end(), stem_bias_.begin(), stem_bias_.end());
    for (const auto& bp : blocks_) {
        for (const auto* v : {&bp.dw_weight, &bp.dw_bias, &bp.ln_gamma, &bp.ln_beta, &bp.pw1_weight, &bp.pw1_bias,
                              &bp.grn_gamma, &bp.grn_beta, &bp.pw2_weight, &bp.pw2_bias, &bp.layer_scale})
            all.insert(all.end(), v->begin(), v->end());
    }
    return all;
}

std::vector<BlockParams>& BoardConvNeXtModel::blocks() {
    return blocks_;
}

const std::vector<BlockParams>& BoardConvNeXtModel::blocks() const {
    return blocks_;
}

std::vector<float> legal_policy_probabilities(const PolicyValueOutput& output,
                                              const std::vector<uint32_t>& legal_moves) {
    check(!legal_moves.empty(), "合法手は1つ以上必要です");
    std::vector<float> logits;
    logits.reserve(legal_moves.size());
    for (const uint32_t move : legal_moves) {
        check(move < output.policy_logits.size(), "合法手の index が policy_size の範囲外です");
        logits.push_back(output.policy_logits[move]);
    }
    return softmax(logits);
}

} // namespace kadoka::weed
