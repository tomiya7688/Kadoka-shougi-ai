// ユナの SIMD カーネルの実装（Issue #316、D-54）。
#include "yuna_simd.h"

#include <cmath>
#include <vector>

#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
#define KADOKA_YUNA_X86 1
#include <immintrin.h>
#else
#define KADOKA_YUNA_X86 0
#endif

namespace {

// {
//   "責務": {"avx2_available": "AVX2 と FMA が使えるかを返す"},
//   "処理": ["__builtin_cpu_supports で両方を確かめる"],
//   "引数": {},
//   "戻り値": {"ok": "使えれば true"}
// }
bool avx2_available() {
#if KADOKA_YUNA_X86
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
    return false;
#endif
}

// {
//   "責務": {"dot_scalar": "行ごとの内積をスカラーで計算する（検査の基準）"},
//   "処理": ["行を順に掛けて足す"],
//   "引数": {"p": "行列 p", "q": "行列 q", "n": "行数", "d": "列数", "out": "結果"},
//   "戻り値": {}
// }
void dot_scalar(const float* p, const float* q, int64_t n, int64_t d, float* out) {
    for (int64_t i = 0; i < n; ++i) {
        double acc = 0.0;
        const float* pi = p + i * d;
        const float* qi = q + i * d;
        for (int64_t j = 0; j < d; ++j) acc += static_cast<double>(pi[j]) * qi[j];
        out[i] = static_cast<float>(acc);
    }
}

// {
//   "責務": {"mix_scalar": "K 個の方策の重み付き和をスカラーで計算する（検査の基準）"},
//   "処理": ["重みを正規化して順に足す"],
//   "引数": {"w": "重み", "pol": "方策の列", "k": "候補数", "n": "行数", "d": "列数", "out": "結果"},
//   "戻り値": {}
// }
void mix_scalar(const float* w, const float* pol, int64_t k, int64_t n, int64_t d, float* out) {
    double total = 0.0;
    for (int64_t c = 0; c < k; ++c) total += w[c];
    for (int64_t x = 0; x < n * d; ++x) out[x] = 0.0f;
    for (int64_t c = 0; c < k; ++c) {
        const float wc = static_cast<float>(w[c] / total);
        const float* src = pol + c * n * d;
        for (int64_t x = 0; x < n * d; ++x) out[x] += wc * src[x];
    }
}

#if KADOKA_YUNA_X86
// {
//   "責務": {"dot_avx2": "行ごとの内積を AVX2 の FMA で計算する"},
//   "処理": ["行の 8 要素ずつ積和し、水平加算してから端数を足す"],
//   "引数": {"p": "行列 p", "q": "行列 q", "n": "行数", "d": "列数", "out": "結果"},
//   "戻り値": {}
// }
__attribute__((target("avx2,fma"))) void dot_avx2(const float* p, const float* q, int64_t n, int64_t d, float* out) {
    for (int64_t i = 0; i < n; ++i) {
        const float* pi = p + i * d;
        const float* qi = q + i * d;
        __m256 acc = _mm256_setzero_ps();
        int64_t j = 0;
        for (; j + 8 <= d; j += 8) acc = _mm256_fmadd_ps(_mm256_loadu_ps(pi + j), _mm256_loadu_ps(qi + j), acc);
        alignas(32) float lanes[8];
        _mm256_store_ps(lanes, acc);
        float sum = lanes[0] + lanes[1] + lanes[2] + lanes[3] + lanes[4] + lanes[5] + lanes[6] + lanes[7];
        for (; j < d; ++j) sum += pi[j] * qi[j];
        out[i] = sum;
    }
}

// {
//   "責務": {"mix_avx2": "K 個の方策の重み付き和を AVX2 の FMA で計算する"},
//   "処理": ["重みを正規化し、各候補について 8 要素ずつ out に積和する"],
//   "引数": {"w": "重み", "pol": "方策の列", "k": "候補数", "n": "行数", "d": "列数", "out": "結果"},
//   "戻り値": {}
// }
__attribute__((target("avx2,fma"))) void mix_avx2(const float* w, const float* pol, int64_t k, int64_t n, int64_t d, float* out) {
    double total = 0.0;
    for (int64_t c = 0; c < k; ++c) total += w[c];
    const int64_t size = n * d;
    for (int64_t x = 0; x < size; ++x) out[x] = 0.0f;
    for (int64_t c = 0; c < k; ++c) {
        const __m256 wc = _mm256_set1_ps(static_cast<float>(w[c] / total));
        const float* src = pol + c * size;
        int64_t x = 0;
        for (; x + 8 <= size; x += 8) {
            __m256 acc = _mm256_loadu_ps(out + x);
            acc = _mm256_fmadd_ps(wc, _mm256_loadu_ps(src + x), acc);
            _mm256_storeu_ps(out + x, acc);
        }
        const float wf = static_cast<float>(w[c] / total);
        for (; x < size; ++x) out[x] += wf * src[x];
    }
}
#endif

}  // namespace

extern "C" {

const char* yuna_backend() { return avx2_available() ? "avx2" : "scalar"; }

int yuna_dot_rows(const float* p, const float* q, int64_t n, int64_t d, float* out) {
    if (!p || !q || !out || n < 0 || d < 1) return -1;
#if KADOKA_YUNA_X86
    if (avx2_available()) {
        dot_avx2(p, q, n, d, out);
        return 0;
    }
#endif
    dot_scalar(p, q, n, d, out);
    return 0;
}

int yuna_mix_rows(const float* w, const float* pol, int64_t k, int64_t n, int64_t d, float* out) {
    if (!w || !pol || !out || k < 1 || n < 0 || d < 1) return -1;
    double total = 0.0;
    for (int64_t c = 0; c < k; ++c) {
        if (w[c] < 0.0f) return -1;
        total += w[c];
    }
    if (total <= 0.0) return -1;
#if KADOKA_YUNA_X86
    if (avx2_available()) {
        mix_avx2(w, pol, k, n, d, out);
        return 0;
    }
#endif
    mix_scalar(w, pol, k, n, d, out);
    return 0;
}

}  // extern "C"
