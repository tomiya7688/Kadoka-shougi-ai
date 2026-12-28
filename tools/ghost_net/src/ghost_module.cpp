#include "kadoka/ghost/ghost_module.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::ghost {

namespace {

constexpr std::uint64_t kBoardSquares = 9 * 9;
constexpr int kBoardSide = 9;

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

namespace {

/*
{
  "責務": { "symmetric_eigenvalues": "対称行列の固有値を Jacobi 法（巡回回転）で求める内部関数" },
  "処理": [
    "非対角成分の二乗和が 1e-24 以下になるか、100 掃引に達するまで、非対角の最大成分を消す回転を順に適用する",
    "対角成分を固有値として返す"
  ],
  "引数": { "matrix": "対称な正方行列（破壊的に回転される複製を渡すこと）" },
  "戻り値": { "eigenvalues": "固有値の一覧（順序は不定）" },
  "補足": ["チャンネル数が数十程度の共分散行列を想定した小規模な実装"]
}
*/
std::vector<double> symmetric_eigenvalues(std::vector<std::vector<double>> matrix) {
    const std::size_t n = matrix.size();
    constexpr int kMaxSweeps = 100;
    constexpr double kOffTolerance = 1e-24;

    for (int sweep = 0; sweep < kMaxSweeps; ++sweep) {
        double off = 0.0;
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                off += matrix[p][q] * matrix[p][q];
            }
        }
        if (off <= kOffTolerance) {
            break;
        }

        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = p + 1; q < n; ++q) {
                const double apq = matrix[p][q];
                if (apq == 0.0) {
                    continue;
                }
                // 回転角を求める（theta が大きくても数値が安定する形）。
                const double theta = (matrix[q][q] - matrix[p][p]) / (2.0 * apq);
                const double t = (theta >= 0.0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0);
                const double s = t * c;

                for (std::size_t k = 0; k < n; ++k) {
                    const double akp = matrix[k][p];
                    const double akq = matrix[k][q];
                    matrix[k][p] = c * akp - s * akq;
                    matrix[k][q] = s * akp + c * akq;
                }
                for (std::size_t k = 0; k < n; ++k) {
                    const double apk = matrix[p][k];
                    const double aqk = matrix[q][k];
                    matrix[p][k] = c * apk - s * aqk;
                    matrix[q][k] = s * apk + c * aqk;
                }
            }
        }
    }

    std::vector<double> eigenvalues(n);
    for (std::size_t i = 0; i < n; ++i) {
        eigenvalues[i] = matrix[i][i];
    }
    return eigenvalues;
}

} // namespace

/*
{
  "責務": { "effective_rank": "チャンネル共分散行列の固有値分布から effective rank を返す" },
  "処理": [
    "チャンネルごとに平均を引き、組ごとの共分散（分母 S - 1）から C x C の共分散行列を作る",
    "対称行列の固有値を求め、負の値は 0 に丸める",
    "総和で正規化した p_i について exp(-sum p_i ln p_i) を返す"
  ],
  "引数": { "activations": "activations[channel][sample] の活性。全チャンネルのサンプル数は同じであること" },
  "戻り値": { "effective_rank": "1 以上 C 以下。チャンネルが 0、サンプルが 2 未満、総分散が 0 のときは 0" },
  "補足": ["1 チャンネルで分散が正なら 1 を返す。数値誤差による微小な負の固有値は 0 とみなす"]
}
*/
double effective_rank(const std::vector<std::vector<double>>& activations) {
    const std::size_t channels = activations.size();
    if (channels == 0) {
        return 0.0;
    }
    const std::size_t samples = activations.front().size();
    if (samples < 2) {
        return 0.0;
    }

    std::vector<double> mean(channels, 0.0);
    for (std::size_t c = 0; c < channels; ++c) {
        double sum = 0.0;
        for (const double v : activations[c]) {
            sum += v;
        }
        mean[c] = sum / static_cast<double>(samples);
    }

    const double denom = static_cast<double>(samples - 1);
    std::vector<std::vector<double>> cov(channels, std::vector<double>(channels, 0.0));
    for (std::size_t i = 0; i < channels; ++i) {
        for (std::size_t j = i; j < channels; ++j) {
            double acc = 0.0;
            for (std::size_t s = 0; s < samples; ++s) {
                acc += (activations[i][s] - mean[i]) * (activations[j][s] - mean[j]);
            }
            cov[i][j] = acc / denom;
            cov[j][i] = cov[i][j];
        }
    }

    std::vector<double> eigenvalues = symmetric_eigenvalues(cov);
    double total = 0.0;
    for (double& lambda : eigenvalues) {
        if (lambda < 0.0) {
            lambda = 0.0;
        }
        total += lambda;
    }
    if (total <= 0.0) {
        return 0.0;
    }

    double entropy = 0.0;
    for (const double lambda : eigenvalues) {
        if (lambda > 0.0) {
            const double p = lambda / total;
            entropy -= p * std::log(p);
        }
    }
    return std::exp(entropy);
}

/*
{
  "責務": { "ghost_module_forward": "9x9 盤面の入力に対し、primary conv・cheap op・連結を行って Ghost Module の出力を計算する" },
  "処理": [
    "形状と重み・入力の長さを検査し、違反なら std::invalid_argument を投げる",
    "1x1 primary conv で intrinsic 特徴を作る",
    "ghost g を intrinsic (g mod intrinsic_channels) の depthwise（ゼロ詰め）で作る",
    "intrinsic の後ろに ghost を連結する。intrinsic_only なら ghost をゼロにする"
  ],
  "引数": {
    "spec": "Ghost Module の形状",
    "weights": "primary と cheap の重み",
    "input": "input[c * 81 + sq] の flat 配列",
    "intrinsic_only": "真なら ghost を切った推論"
  },
  "戻り値": { "output": "output[c * 81 + sq] の flat 配列。長さは out_channels * 81" },
  "補足": ["活性化関数は掛けない（呼び出し側の層で掛ける）", "cheap op の ghost は同じ盤面位置の周辺だけを見る（stride 1、ゼロ詰め）"]
}
*/
std::vector<float> ghost_module_forward(const GhostModuleSpec& spec, const GhostModuleWeights& weights,
                                        const std::vector<float>& input, bool intrinsic_only) {
    if (const auto error = ghost_module_spec_error(spec)) {
        throw std::invalid_argument(*error);
    }
    const GhostModuleCost cost = ghost_module_cost(spec);
    const std::size_t in = spec.in_channels;
    const std::size_t intrinsic = cost.intrinsic_channels;
    const std::size_t ghost = cost.ghost_channels;
    const std::size_t out = spec.out_channels;
    const int kernel = static_cast<int>(spec.cheap_kernel);
    const int pad = kernel / 2;
    constexpr std::size_t kSquares = 81;

    if (weights.primary.size() != in * intrinsic) {
        throw std::invalid_argument("primary の長さは in_channels * intrinsic_channels にする");
    }
    if (weights.cheap.size() != ghost * static_cast<std::size_t>(kernel * kernel)) {
        throw std::invalid_argument("cheap の長さは ghost_channels * cheap_kernel * cheap_kernel にする");
    }
    if (input.size() != in * kSquares) {
        throw std::invalid_argument("input の長さは in_channels * 81 にする");
    }

    std::vector<float> output(out * kSquares, 0.0f);

    // intrinsic: 1x1 primary conv（盤面の各マスで入力チャンネルの線形結合）。
    for (std::size_t i = 0; i < intrinsic; ++i) {
        for (std::size_t sq = 0; sq < kSquares; ++sq) {
            float acc = 0.0f;
            for (std::size_t c = 0; c < in; ++c) {
                acc += weights.primary[i * in + c] * input[c * kSquares + sq];
            }
            output[i * kSquares + sq] = acc;
        }
    }

    // ghost: intrinsic の depthwise（ゼロ詰め、stride 1）。intrinsic_only なら 0 のまま残す。
    if (intrinsic_only) {
        return output;
    }
    for (std::size_t g = 0; g < ghost; ++g) {
        const std::size_t source = g % intrinsic;
        const std::size_t target = intrinsic + g;
        const float* filter = &weights.cheap[g * static_cast<std::size_t>(kernel * kernel)];
        for (int r = 0; r < kBoardSide; ++r) {
            for (int col = 0; col < kBoardSide; ++col) {
                float acc = 0.0f;
                for (int kr = 0; kr < kernel; ++kr) {
                    for (int kc = 0; kc < kernel; ++kc) {
                        const int rr = r + kr - pad;
                        const int cc = col + kc - pad;
                        if (rr < 0 || rr >= kBoardSide || cc < 0 || cc >= kBoardSide) {
                            continue;
                        }
                        acc += filter[kr * kernel + kc] *
                               output[source * kSquares + static_cast<std::size_t>(rr * kBoardSide + cc)];
                    }
                }
                output[target * kSquares + static_cast<std::size_t>(r * kBoardSide + col)] = acc;
            }
        }
    }
    return output;
}

} // namespace kadoka::shogi::ghost
