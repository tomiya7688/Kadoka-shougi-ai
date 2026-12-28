#include "kadoka/ghost/ghost_module.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::ghost {

namespace {

constexpr std::uint64_t kBoardSquares = 9 * 9;
constexpr int kBoardSide = 9;

/*
{
  "責務": { "symmetric_eigenvalues": "対称行列の固有値を Jacobi 法の回転で求める" },
  "処理": [
    "非対角成分の二乗和が十分小さくなるまで、最大の非対角成分を選んで回転で消す（cyclic sweep）",
    "sweep の上限は 100 回。上限に達したら、その時点の対角成分を固有値とみなす",
    "対角成分を固有値として返す"
  ],
  "引数": { "matrix": "対称な正方行列。matrix[i][j] と matrix[j][i] は同じ値であること" },
  "戻り値": { "eigenvalues": "固有値の一覧（順序は問わない）" },
  "補足": ["呼び出し側が C x C の Gram 行列だけを渡す。小さい行列（チャンネル数程度）を想定する"]
}
*/
std::vector<double> symmetric_eigenvalues(std::vector<std::vector<double>> matrix) {
    const std::size_t n = matrix.size();
    constexpr int kMaxSweeps = 100; // Jacobi の sweep 上限（Issue #401 の暫定。実測後に見直す）
    for (int sweep = 0; sweep < kMaxSweeps; ++sweep) {
        double off = 0.0;
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                off += matrix[p][q] * matrix[p][q];
            }
        }
        if (off <= 1e-30) {
            break;
        }
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                if (matrix[p][q] == 0.0) {
                    continue;
                }
                // 2x2 部分の回転角を求めて p, q 成分を消す
                const double theta = (matrix[q][q] - matrix[p][p]) / (2.0 * matrix[p][q]);
                const double t = (theta >= 0.0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0);
                const double s = t * c;
                for (std::size_t k = 0; k < n; ++k) {
                    const double mkp = matrix[k][p];
                    const double mkq = matrix[k][q];
                    matrix[k][p] = c * mkp - s * mkq;
                    matrix[k][q] = s * mkp + c * mkq;
                }
                for (std::size_t k = 0; k < n; ++k) {
                    const double mpk = matrix[p][k];
                    const double mqk = matrix[q][k];
                    matrix[p][k] = c * mpk - s * mqk;
                    matrix[q][k] = s * mpk + c * mqk;
                }
            }
        }
    }
    std::vector<double> eigenvalues(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        eigenvalues[i] = matrix[i][i];
    }
    return eigenvalues;
}

} // namespace

std::optional<std::string> ghost_module_spec_error(const GhostModuleSpec& spec) {
    if (spec.in_channels == 0) {
        return std::string("in_channels は 1 以上にする");
    }
    if (spec.out_channels == 0) {
        return std::string("out_channels は 1 以上にする");
    }
    if (spec.ratio < 1 || spec.ratio > 4) {
        return std::string("ratio は 1, 2, 3, 4 のいずれかにする");
    }
    if (spec.cheap_kernel != 3 && spec.cheap_kernel != 5) {
        return std::string("cheap_kernel は 3 か 5 にする");
    }
    return std::nullopt;
}

GhostModuleCost ghost_module_cost(const GhostModuleSpec& spec) {
    if (const auto error = ghost_module_spec_error(spec)) {
        throw std::invalid_argument(*error);
    }

    GhostModuleCost cost;
    cost.intrinsic_channels = (spec.out_channels + spec.ratio - 1) / spec.ratio;
    cost.ghost_channels = spec.out_channels - cost.intrinsic_channels;

    const std::uint64_t in = spec.in_channels;
    const std::uint64_t intrinsic = cost.intrinsic_channels;
    const std::uint64_t ghost = cost.ghost_channels;
    const std::uint64_t kernel = spec.cheap_kernel;
    const std::uint64_t out = spec.out_channels;

    cost.primary_params = in * intrinsic;
    cost.cheap_params = ghost * kernel * kernel;
    cost.dense_params = in * out;

    cost.primary_macs = cost.primary_params * kBoardSquares;
    cost.cheap_macs = cost.cheap_params * kBoardSquares;
    cost.dense_macs = cost.dense_params * kBoardSquares;
    return cost;
}

std::vector<GhostFeatureSlot> ghost_feature_plan(const GhostModuleSpec& spec) {
    if (const auto error = ghost_module_spec_error(spec)) {
        throw std::invalid_argument(*error);
    }

    // 本数は ghost_module_cost と同じ規則で求め、計算の食い違いを防ぐ（Issue #401）
    const GhostModuleCost cost = ghost_module_cost(spec);
    std::vector<GhostFeatureSlot> slots;
    slots.reserve(spec.out_channels);

    for (std::uint32_t i = 0; i < cost.intrinsic_channels; ++i) {
        GhostFeatureSlot slot;
        slot.kind = GhostFeatureKind::Intrinsic;
        slot.source_intrinsic = i;
        slot.ghost_ordinal = 0;
        slots.push_back(slot);
    }

    // ratio 1 では ghost が 0 本のため、除算の分母 ratio - 1 は ghost があるときだけ使う
    for (std::uint32_t g = 0; g < cost.ghost_channels; ++g) {
        GhostFeatureSlot slot;
        slot.kind = GhostFeatureKind::Ghost;
        slot.source_intrinsic = g / (spec.ratio - 1);
        slot.ghost_ordinal = g;
        slots.push_back(slot);
    }
    return slots;
}

double ghost_utility(double full_score, double intrinsic_only_score) {
    return full_score - intrinsic_only_score;
}

double mean_abs_channel_correlation(const std::vector<std::vector<double>>& activations) {
    const std::size_t channels = activations.size();
    if (channels < 2) {
        return 0.0;
    }
    const std::size_t samples = activations.front().size();
    if (samples < 2) {
        return 0.0;
    }

    std::vector<double> mean(channels, 0.0);
    std::vector<double> norm(channels, 0.0);
    for (std::size_t c = 0; c < channels; ++c) {
        double sum = 0.0;
        for (const double v : activations[c]) {
            sum += v;
        }
        mean[c] = sum / static_cast<double>(samples);
        double sq = 0.0;
        for (const double v : activations[c]) {
            sq += (v - mean[c]) * (v - mean[c]);
        }
        norm[c] = std::sqrt(sq);
    }

    double total = 0.0;
    std::size_t pairs = 0;
    for (std::size_t i = 0; i < channels; ++i) {
        for (std::size_t j = i + 1; j < channels; ++j) {
            ++pairs;
            if (norm[i] == 0.0 || norm[j] == 0.0) {
                continue;
            }
            double cov = 0.0;
            for (std::size_t s = 0; s < samples; ++s) {
                cov += (activations[i][s] - mean[i]) * (activations[j][s] - mean[j]);
            }
            total += std::fabs(cov / (norm[i] * norm[j]));
        }
    }
    return total / static_cast<double>(pairs);
}

double effective_rank(const std::vector<std::vector<double>>& activations) {
    const std::size_t channels = activations.size();
    if (channels < 1) {
        return 0.0;
    }
    const std::size_t samples = activations.front().size();
    if (samples < 2) {
        return 0.0;
    }

    // チャンネルごとにサンプル方向の平均を引いた行列 X（C x S）を作る
    std::vector<std::vector<double>> centered(channels, std::vector<double>(samples, 0.0));
    for (std::size_t c = 0; c < channels; ++c) {
        double sum = 0.0;
        for (const double v : activations[c]) {
            sum += v;
        }
        const double mean = sum / static_cast<double>(samples);
        for (std::size_t s = 0; s < samples; ++s) {
            centered[c][s] = activations[c][s] - mean;
        }
    }

    // Gram 行列 G = X X^T の固有値が特異値の二乗になる
    std::vector<std::vector<double>> gram(channels, std::vector<double>(channels, 0.0));
    for (std::size_t i = 0; i < channels; ++i) {
        for (std::size_t j = i; j < channels; ++j) {
            double dot = 0.0;
            for (std::size_t s = 0; s < samples; ++s) {
                dot += centered[i][s] * centered[j][s];
            }
            gram[i][j] = dot;
            gram[j][i] = dot;
        }
    }

    const std::vector<double> eigen = symmetric_eigenvalues(gram);
    std::vector<double> sigma;
    sigma.reserve(eigen.size());
    double sigma_sum = 0.0;
    for (const double lambda : eigen) {
        // 数値誤差で負になった固有値は 0 とみなす
        const double s = std::sqrt(lambda > 0.0 ? lambda : 0.0);
        sigma.push_back(s);
        sigma_sum += s;
    }
    if (sigma_sum <= 0.0) {
        return 0.0;
    }

    double entropy = 0.0;
    for (const double s : sigma) {
        if (s <= 0.0) {
            continue;
        }
        const double p = s / sigma_sum;
        entropy -= p * std::log(p);
    }
    return std::exp(entropy);
}

std::optional<std::string> ghost_bottleneck_spec_error(const GhostBottleneckSpec& spec) {
    if (spec.mid_channels == 0) {
        return std::string("mid_channels は 1 以上にする");
    }
    if (spec.out_channels == 0) {
        return std::string("out_channels は 1 以上にする");
    }
    // expand と project の形状は Ghost Module と同じ規則で検査する
    const GhostModuleSpec expand{spec.in_channels, spec.mid_channels, spec.ratio, spec.cheap_kernel};
    if (const auto error = ghost_module_spec_error(expand)) {
        return std::string("expand: ") + *error;
    }
    const GhostModuleSpec project{spec.mid_channels, spec.out_channels, spec.ratio, spec.cheap_kernel};
    if (const auto error = ghost_module_spec_error(project)) {
        return std::string("project: ") + *error;
    }
    return std::nullopt;
}

GhostBottleneckCost ghost_bottleneck_cost(const GhostBottleneckSpec& spec) {
    if (const auto error = ghost_bottleneck_spec_error(spec)) {
        throw std::invalid_argument(*error);
    }

    GhostBottleneckCost cost;
    cost.residual = spec.in_channels == spec.out_channels;
    cost.expand =
        ghost_module_cost(GhostModuleSpec{spec.in_channels, spec.mid_channels, spec.ratio, spec.cheap_kernel});
    cost.project =
        ghost_module_cost(GhostModuleSpec{spec.mid_channels, spec.out_channels, spec.ratio, spec.cheap_kernel});
    cost.total_params =
        cost.expand.primary_params + cost.expand.cheap_params + cost.project.primary_params + cost.project.cheap_params;
    cost.total_macs =
        cost.expand.primary_macs + cost.expand.cheap_macs + cost.project.primary_macs + cost.project.cheap_macs;
    return cost;
}

/*
{
  "責務": { "board_ghost_chain_spec_error": "Board-GhostNet の連結形状（stem と段の列）を検査し、最初の違反を返す" },
  "処理": [
    "段が 1 つも無ければ違反とする",
    "board_size が 9 でなければ違反とする（9x9 維持）",
    "stride が 1 でなければ違反とする（downsample なし）",
    "stem_channels が 0 なら違反とする",
    "各段を ghost_bottleneck_spec_error で検査し、違反なら段番号つきで返す",
    "前段の出力（初めは stem_channels）と次段の in_channels が一致しなければ違反とする"
  ],
  "引数": { "spec": "検査する連結形状" },
  "戻り値": { "error": "違反が無ければ std::nullopt。違反があれば最初の理由を日本語の文字列で返す" },
  "補足": ["例外は投げない。計算は行わず、形状の整合だけを見る"]
}
*/
std::optional<std::string> board_ghost_chain_spec_error(const BoardGhostChainSpec& spec) {
    if (spec.stages.empty()) {
        return std::string("stages は 1 段以上にする");
    }
    if (spec.board_size != 9) {
        return std::string("board_size は 9 にする（9x9 を維持する）");
    }
    if (spec.stride != 1) {
        return std::string("stride は 1 にする（downsample なし）");
    }
    if (spec.stem_channels == 0) {
        return std::string("stem_channels は 1 以上にする");
    }

    std::uint32_t previous_out = spec.stem_channels;
    for (std::size_t index = 0; index < spec.stages.size(); ++index) {
        const GhostBottleneckSpec& stage = spec.stages[index];
        const std::string stage_label = "stage " + std::to_string(index) + ": ";
        if (const auto error = ghost_bottleneck_spec_error(stage)) {
            return stage_label + *error;
        }
        if (stage.in_channels != previous_out) {
            return stage_label + "in_channels " + std::to_string(stage.in_channels) + " が前段の出力 " +
                   std::to_string(previous_out) + " と一致しない";
        }
        previous_out = stage.out_channels;
    }
    return std::nullopt;
}

/*
{
  "責務": { "ghost_module_forward": "Ghost Module の順伝播（primary・cheap・連結）を 9x9 の flat 配列で計算する（#401）" },
  "処理": ["形状と長さを検査する", "primary の線形結合を作る", "ghost を depthwise で作る（intrinsic_only なら省く）"],
  "引数": {
    "spec": "形状",
    "weights": "重みとバイアス",
    "input": "入力面",
    "intrinsic_only": "ghost を切るか",
    "relu": "ReLU を掛けるか"
  },
  "戻り値": { "output": "out_channels * 81 の配列" },
  "エラー": "不正な形状・長さは std::invalid_argument"
}
*/
std::vector<float> ghost_module_forward(const GhostModuleSpec& spec, const GhostModuleWeights& weights,
                                        const std::vector<float>& input, bool intrinsic_only, bool relu) {
    const GhostModuleCost cost = ghost_module_cost(spec);
    const std::size_t in = spec.in_channels;
    const std::size_t intrinsic = cost.intrinsic_channels;
    const std::size_t ghost = cost.ghost_channels;
    const int kernel = static_cast<int>(spec.cheap_kernel);
    const int pad = kernel / 2;
    constexpr std::size_t kSquares = kBoardSquares;

    if (weights.primary.size() != in * intrinsic) {
        throw std::invalid_argument("primary の長さは in_channels * intrinsic_channels にする");
    }
    if (weights.cheap.size() != ghost * static_cast<std::size_t>(kernel * kernel)) {
        throw std::invalid_argument("cheap の長さは ghost_channels * cheap_kernel * cheap_kernel にする");
    }
    if ((!weights.primary_bias.empty() && weights.primary_bias.size() != intrinsic) ||
        (!weights.cheap_bias.empty() && weights.cheap_bias.size() != ghost)) {
        throw std::invalid_argument("bias の長さは対応するチャンネル数にする（空はバイアスなし）");
    }
    if (input.size() != in * kSquares) {
        throw std::invalid_argument("input の長さは in_channels * 81 にする");
    }

    std::vector<float> output(static_cast<std::size_t>(spec.out_channels) * kSquares, 0.0f);

    for (std::size_t i = 0; i < intrinsic; ++i) {
        float* target = &output[i * kSquares];
        if (!weights.primary_bias.empty()) {
            std::fill(target, target + kSquares, weights.primary_bias[i]);
        }
        for (std::size_t c = 0; c < in; ++c) {
            const float w = weights.primary[i * in + c];
            for (std::size_t sq = 0; sq < kSquares; ++sq) {
                target[sq] += w * input[c * kSquares + sq];
            }
        }
        if (relu) {
            std::transform(target, target + kSquares, target, [](float v) { return std::max(v, 0.0f); });
        }
    }

    if (intrinsic_only) {
        return output;
    }
    for (std::size_t g = 0; g < ghost; ++g) {
        // ghost_feature_plan と同じ対応規則（#401）
        const std::size_t source = g / (spec.ratio - 1);
        const float* filter = &weights.cheap[g * static_cast<std::size_t>(kernel * kernel)];
        const float* plane = &output[source * kSquares];
        float* target = &output[(intrinsic + g) * kSquares];
        std::fill(target, target + kSquares, weights.cheap_bias.empty() ? 0.0f : weights.cheap_bias[g]);
        // primary と同じく重みを外側に回し、行内をベクトル化できる形にする（ゼロ詰めは範囲の制限で表す）
        for (int kr = 0; kr < kernel; ++kr) {
            for (int kc = 0; kc < kernel; ++kc) {
                const float value = filter[kr * kernel + kc];
                const int dr = kr - pad;
                const int dc = kc - pad;
                for (int r = std::max(0, -dr); r < std::min(kBoardSide, kBoardSide - dr); ++r) {
                    for (int col = std::max(0, -dc); col < std::min(kBoardSide, kBoardSide - dc); ++col) {
                        target[r * kBoardSide + col] += value * plane[(r + dr) * kBoardSide + col + dc];
                    }
                }
            }
        }
        if (relu) {
            std::transform(target, target + kSquares, target, [](float v) { return std::max(v, 0.0f); });
        }
    }
    return output;
}

} // namespace kadoka::shogi::ghost
