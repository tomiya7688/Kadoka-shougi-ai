// 真昼のほうき星（#308）の分布 Value の推論カーネル。
// 標準化・線形写像・softmax を、スカラー版と AVX2+FMA の明示的な SIMD 版で提供する。
// 実行時に CPU の対応を調べ、使えれば SIMD 版へ振り分ける。結果は numpy の実装と 1e-10 の範囲で一致する。
#include <algorithm>
#include <cmath>
#include <cstddef>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#define HIRUMAE_HAS_X86 1
#endif

namespace {

// {
//   責務: [softmax_row: ロジット 1 行を、最大値を引いて安定に softmax にする],
//   引数: [logits: 入力のロジット] [classes: 要素数] [out: 出力（和が 1）],
//   副作用: [out を書く]
// }
void softmax_row(const double* logits, int classes, double* out) {
    double top = logits[0];
    for (int c = 1; c < classes; ++c)
        top = std::max(top, logits[c]);
    double total = 0.0;
    for (int c = 0; c < classes; ++c) {
        out[c] = std::exp(logits[c] - top);
        total += out[c];
    }
    for (int c = 0; c < classes; ++c)
        out[c] /= total;
}

} // namespace

extern "C" {

// {
//   責務: [hirumae_predict_probs_scalar: スカラー版の推論（基準）],
//   処理: [1: (x - mean) / scale で標準化する] [2: 重みと内積して bias を足す] [3: softmax にする],
//   引数: [n: 局面数] [dim: 特徴量の次元] [classes: 支持点の数] [x: n×dim] [mean・scale: dim] [w: classes×dim] [b: classes] [out: n×classes],
//   副作用: [out を書く]
// }
void hirumae_predict_probs_scalar(int n, int dim, int classes, const double* x, const double* mean, const double* scale,
                                  const double* w, const double* b, double* out) {
    double logits[64];
    for (int i = 0; i < n; ++i) {
        for (int c = 0; c < classes; ++c) {
            double acc = 0.0;
            for (int d = 0; d < dim; ++d)
                acc += ((x[i * dim + d] - mean[d]) / scale[d]) * w[c * dim + d];
            logits[c] = acc + b[c];
        }
        softmax_row(logits, classes, out + i * classes);
    }
}

#ifdef HIRUMAE_HAS_X86
// {
//   責務: [hirumae_predict_probs_avx2: AVX2+FMA の明示的な SIMD 版の推論],
//   処理: [1: 4 要素ずつ標準化する] [2: 支持点ごとに FMA で内積を積む] [3: 水平加算して bias を足し softmax にする（端数はスカラー）],
//   引数: [hirumae_predict_probs_scalar と同じ],
//   副作用: [out を書く]
// }
__attribute__((target("avx2,fma"))) void hirumae_predict_probs_avx2(int n, int dim, int classes, const double* x,
                                                                    const double* mean, const double* scale,
                                                                    const double* w, const double* b, double* out) {
    double logits[64];
    double z[256];
    const int vec_end = dim - dim % 4;
    for (int i = 0; i < n; ++i) {
        const double* row = x + i * dim;
        for (int d = 0; d < vec_end; d += 4) {
            const __m256d v = _mm256_div_pd(_mm256_sub_pd(_mm256_loadu_pd(row + d), _mm256_loadu_pd(mean + d)),
                                            _mm256_loadu_pd(scale + d));
            _mm256_storeu_pd(z + d, v);
        }
        for (int d = vec_end; d < dim; ++d)
            z[d] = (row[d] - mean[d]) / scale[d];
        for (int c = 0; c < classes; ++c) {
            __m256d acc = _mm256_setzero_pd();
            const double* wc = w + c * dim;
            for (int d = 0; d < vec_end; d += 4)
                acc = _mm256_fmadd_pd(_mm256_loadu_pd(z + d), _mm256_loadu_pd(wc + d), acc);
            alignas(32) double lanes[4];
            _mm256_store_pd(lanes, acc);
            double sum = (lanes[0] + lanes[1]) + (lanes[2] + lanes[3]);
            for (int d = vec_end; d < dim; ++d)
                sum += z[d] * wc[d];
            logits[c] = sum + b[c];
        }
        softmax_row(logits, classes, out + i * classes);
    }
}
#endif

// { 責務: [hirumae_kernel_has_avx2: この CPU が AVX2 と FMA を使えるかを返す], 戻り値: [使えれば 1] }
int hirumae_kernel_has_avx2() {
#ifdef HIRUMAE_HAS_X86
    return (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) ? 1 : 0;
#else
    return 0;
#endif
}

// {
//   責務: [hirumae_predict_probs: CPU に応じて AVX2 版かスカラー版へ振り分ける],
//   引数: [hirumae_predict_probs_scalar と同じ。dim は 256 以下、classes は 64 以下],
//   戻り値: [0 なら成功、-1 なら引数が範囲外]
// }
int hirumae_predict_probs(int n, int dim, int classes, const double* x, const double* mean, const double* scale,
                          const double* w, const double* b, double* out) {
    if (n < 0 || dim <= 0 || dim > 256 || classes <= 0 || classes > 64)
        return -1;
#ifdef HIRUMAE_HAS_X86
    if (hirumae_kernel_has_avx2()) {
        hirumae_predict_probs_avx2(n, dim, classes, x, mean, scale, w, b, out);
        return 0;
    }
#endif
    hirumae_predict_probs_scalar(n, dim, classes, x, mean, scale, w, b, out);
    return 0;
}

} // extern "C"
