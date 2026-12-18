#include "kadoka/episodic/similarity.hpp"

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#define KADOKA_EPISODIC_AVX2_BUILT 1
#include <immintrin.h>
#else
#define KADOKA_EPISODIC_AVX2_BUILT 0
#endif

namespace kadoka::episodic {

// {
//   責務: [dot_scalar: 逐次の積和で内積を求める],
//   処理: [1: 先頭から順に積を加算する],
//   引数: [a: 先頭要素] [b: 先頭要素] [n: 要素数],
//   戻り値: [内積],
//   補足: [比較の基準。副作用なし]
// }
float dot_scalar(const float* a, const float* b, std::size_t n) {
    float sum = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        sum += a[i] * b[i];
    }
    return sum;
}

#if KADOKA_EPISODIC_AVX2_BUILT

// {
//   責務: [dot_avx2: AVX2 の8要素並列積和で内積を求める],
//   処理: [1: 8要素ずつ積和する] [2: 8レーンを水平加算する] [3: 残りを逐次加算する],
//   引数: [a: 先頭要素] [b: 先頭要素] [n: 要素数],
//   戻り値: [内積],
//   補足: [AVX2 対応CPUでのみ呼ぶ。target属性により他の翻訳単位へAVX2命令は漏れない]
// }
__attribute__((target("avx2"))) float dot_avx2(const float* a, const float* b, std::size_t n) {
    __m256 acc = _mm256_setzero_ps();
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256 va = _mm256_loadu_ps(a + i);
        const __m256 vb = _mm256_loadu_ps(b + i);
        acc = _mm256_add_ps(acc, _mm256_mul_ps(va, vb));
    }
    alignas(32) float lanes[8];
    _mm256_store_ps(lanes, acc);
    float sum = lanes[0] + lanes[1] + lanes[2] + lanes[3] + lanes[4] + lanes[5] + lanes[6] + lanes[7];
    for (; i < n; ++i) {
        sum += a[i] * b[i];
    }
    return sum;
}

// {
//   責務: [simd_available: 実行中のCPUがAVX2を使えるかを返す],
//   処理: [1: CPU機能を問い合わせる],
//   引数: [],
//   戻り値: [AVX2 が使えるなら true],
//   補足: [副作用なし]
// }
bool simd_available() {
    static const bool available = __builtin_cpu_supports("avx2") != 0;
    return available;
}

#else

// {
//   責務: [dot_avx2: AVX2 が無いビルドでは逐次実装へ委譲する],
//   処理: [1: dot_scalar を呼ぶ],
//   引数: [a: 先頭要素] [b: 先頭要素] [n: 要素数],
//   戻り値: [内積],
//   補足: [x86_64 以外のビルド用の互換実装]
// }
float dot_avx2(const float* a, const float* b, std::size_t n) {
    return dot_scalar(a, b, n);
}

// {
//   責務: [simd_available: AVX2 が無いビルドでは常に false],
//   処理: [1: false を返す],
//   引数: [],
//   戻り値: [false],
//   補足: [副作用なし]
// }
bool simd_available() {
    return false;
}

#endif

// {
//   責務: [dot_product: 利用可能な最速の実装で内積を求める],
//   処理: [1: AVX2 が使えれば dot_avx2、無ければ dot_scalar を呼ぶ],
//   引数: [a: 先頭要素] [b: 先頭要素] [n: 要素数],
//   戻り値: [内積],
//   補足: [副作用なし]
// }
float dot_product(const float* a, const float* b, std::size_t n) {
    return simd_available() ? dot_avx2(a, b, n) : dot_scalar(a, b, n);
}

} // namespace kadoka::episodic
