// ヒトモドキの推論ホットパス（行列ベクトル積・注意）の明示 AVX2 カーネル（Issue #315、D-51）。
// 実行時に AVX2 と FMA の有無を調べ、無い CPU ではスカラー版へ戻す。結果は torch 経路と同じ式で計算する。

#include <cmath>
#include <cstddef>
#include <cstdint>

#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#define HM_X86 1
#else
#define HM_X86 0
#endif

namespace {

/*
{
  "責務": {"dot_scalar": "2 つのベクトルの内積をスカラーで求める"},
  "処理": ["要素ごとに掛けて足す"],
  "引数": {"a": "先頭", "b": "先頭", "n": "要素数"},
  "戻り値": {"sum": "内積"}
}
*/
float dot_scalar(const float* a, const float* b, int n) {
    float sum = 0.0f;
    for (int i = 0; i < n; ++i) sum += a[i] * b[i];
    return sum;
}

#if HM_X86
/*
{
  "責務": {"dot_avx2": "AVX2 と FMA で内積を求める"},
  "処理": ["8 要素ずつ FMA で累積する", "残りはスカラーで足す", "8 レーンを横に足す"],
  "引数": {"a": "先頭", "b": "先頭", "n": "要素数"},
  "戻り値": {"sum": "内積"}
}
*/
__attribute__((target("avx2,fma"))) float dot_avx2(const float* a, const float* b, int n) {
    __m256 acc = _mm256_setzero_ps();
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        acc = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), acc);
    }
    __m128 lo = _mm256_castps256_ps128(acc);
    __m128 hi = _mm256_extractf128_ps(acc, 1);
    __m128 s = _mm_add_ps(lo, hi);
    s = _mm_hadd_ps(s, s);
    s = _mm_hadd_ps(s, s);
    float sum = _mm_cvtss_f32(s);
    for (; i < n; ++i) sum += a[i] * b[i];
    return sum;
}

/*
{
  "責務": {"axpy_avx2": "y に a*x を AVX2 と FMA で足す"},
  "処理": ["8 要素ずつ y = a*x + y を FMA で計算する", "残りはスカラーで計算する"],
  "引数": {"a": "係数", "x": "ベクトル", "y": "足される先（書き換える）", "n": "要素数"},
  "戻り値": {}
}
*/
__attribute__((target("avx2,fma"))) void axpy_avx2(float a, const float* x, float* y, int n) {
    __m256 va = _mm256_set1_ps(a);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        _mm256_storeu_ps(y + i, _mm256_fmadd_ps(va, _mm256_loadu_ps(x + i), _mm256_loadu_ps(y + i)));
    }
    for (; i < n; ++i) y[i] += a * x[i];
}

/*
{
  "責務": {"exp256_ps": "8 要素の指数関数を AVX2 と FMA で近似する（Cephes 系の多項式）"},
  "処理": ["入力を ±88.37 に収める", "log2(e) 倍して整数部 fx を床関数で求める", "fx·ln2 を引いて |r| を小さくする", "5 次の多項式で exp(r) を近似する", "2^fx を指数部のビットで作って掛ける"],
  "引数": {"x": "8 要素の入力"},
  "戻り値": {"y": "8 要素の exp(x) の近似（相対誤差は約 2e-7）"}
}
*/
__attribute__((target("avx2,fma"))) static inline __m256 exp256_ps(__m256 x) {
    x = _mm256_min_ps(x, _mm256_set1_ps(88.3762626647949f));
    x = _mm256_max_ps(x, _mm256_set1_ps(-88.3762626647949f));
    __m256 fx = _mm256_floor_ps(_mm256_fmadd_ps(x, _mm256_set1_ps(1.44269504088896341f), _mm256_set1_ps(0.5f)));
    __m256 r = _mm256_sub_ps(x, _mm256_mul_ps(fx, _mm256_set1_ps(0.693359375f)));
    r = _mm256_sub_ps(r, _mm256_mul_ps(fx, _mm256_set1_ps(-2.12194440e-4f)));
    __m256 p = _mm256_set1_ps(1.9875691500e-4f);
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(1.3981999507e-3f));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(8.3334519073e-3f));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(4.1665795894e-2f));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(1.6666665459e-1f));
    p = _mm256_fmadd_ps(p, r, _mm256_set1_ps(5.0000001201e-1f));
    __m256 r2 = _mm256_mul_ps(r, r);
    __m256 y = _mm256_add_ps(_mm256_fmadd_ps(p, r2, r), _mm256_set1_ps(1.0f));
    __m256i e = _mm256_slli_epi32(_mm256_add_epi32(_mm256_cvtps_epi32(fx), _mm256_set1_epi32(127)), 23);
    return _mm256_mul_ps(y, _mm256_castsi256_ps(e));
}

/*
{
  "責務": {"exp_sub_avx2": "x[i] を exp(x[i] - m) に置き換え、その総和を返す（softmax の指数部）"},
  "処理": ["8 要素ずつ exp256_ps で指数を取り、総和を並列に累積する", "残りはスカラーの std::exp で計算する"],
  "引数": {"x": "書き換える先頭（長さ n）", "n": "要素数", "m": "引く最大値"},
  "戻り値": {"total": "指数の総和"}
}
*/
__attribute__((target("avx2,fma"))) float exp_sub_avx2(float* x, int n, float m) {
    __m256 vm = _mm256_set1_ps(m);
    __m256 acc = _mm256_setzero_ps();
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 e = exp256_ps(_mm256_sub_ps(_mm256_loadu_ps(x + i), vm));
        _mm256_storeu_ps(x + i, e);
        acc = _mm256_add_ps(acc, e);
    }
    __m128 s = _mm_add_ps(_mm256_castps256_ps128(acc), _mm256_extractf128_ps(acc, 1));
    s = _mm_hadd_ps(s, s);
    s = _mm_hadd_ps(s, s);
    float total = _mm_cvtss_f32(s);
    for (; i < n; ++i) {
        x[i] = std::exp(x[i] - m);
        total += x[i];
    }
    return total;
}
#endif

/*
{
  "責務": {"use_avx2": "この CPU で AVX2 と FMA を使えるかを返す"},
  "処理": ["x86 なら __builtin_cpu_supports で調べる", "x86 以外は偽"],
  "引数": {},
  "戻り値": {"ok": "使えれば真"}
}
*/
bool use_avx2() {
#if HM_X86
    static const bool ok = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
    return ok;
#else
    return false;
#endif
}

}  // namespace

extern "C" {

/*
{
  "責務": {"hm_has_avx2": "AVX2 と FMA の経路が使えるかを Python へ返す"},
  "処理": ["use_avx2 を返す"],
  "引数": {},
  "戻り値": {"ok": "1 なら AVX2 経路、0 ならスカラー"}
}
*/
int hm_has_avx2(void) { return use_avx2() ? 1 : 0; }

/*
{
  "責務": {"hm_gemv": "y = W x + b を行ごとの内積で計算する（torch.nn.Linear と同じ式）"},
  "処理": ["行ごとに W の行と x の内積を求める", "b があれば足す", "AVX2 が使えれば AVX2 の内積を使う"],
  "引数": {
    "w": "rows×cols の行優先の重み",
    "x": "cols 個の入力",
    "b": "rows 個のバイアス。NULL なら無し",
    "rows": "出力の次元",
    "cols": "入力の次元",
    "y": "rows 個の出力（書き込む）"
  },
  "戻り値": {}
}
*/
void hm_gemv(const float* w, const float* x, const float* b, int rows, int cols, float* y) {
    bool fast = use_avx2();
    for (int r = 0; r < rows; ++r) {
        const float* row = w + static_cast<std::size_t>(r) * static_cast<std::size_t>(cols);
#if HM_X86
        float v = fast ? dot_avx2(row, x, cols) : dot_scalar(row, x, cols);
#else
        float v = dot_scalar(row, x, cols);
#endif
        y[r] = b != nullptr ? v + b[r] : v;
    }
}

/*
{
  "責務": {"hm_attention": "1 つの問いに対する注意（因果の窓の中の鍵と値）を、ヘッドごとに計算する"},
  "処理": ["ヘッドごとに鍵との内積を取り、scale を掛ける", "最大値を引いて softmax を取る", "値の重み付き和を出す"],
  "引数": {
    "q": "heads×dh の問い",
    "k": "heads×len×dh の鍵（ヘッドごとに連続）",
    "v": "heads×len×dh の値（ヘッドごとに連続）",
    "heads": "ヘッド数",
    "len": "見てよい位置の数",
    "dh": "ヘッドの次元",
    "scale": "1/sqrt(dh)",
    "out": "heads×dh の出力（書き込む）",
    "scratch": "len 個の作業領域"
  },
  "戻り値": {}
}
*/
void hm_attention(const float* q, const float* k, const float* v, int heads, int len, int dh, float scale, float* out, float* scratch) {
    bool fast = use_avx2();
    for (int h = 0; h < heads; ++h) {
        const float* qh = q + static_cast<std::size_t>(h) * dh;
        const float* kh = k + static_cast<std::size_t>(h) * len * dh;
        const float* vh = v + static_cast<std::size_t>(h) * len * dh;
        float* oh = out + static_cast<std::size_t>(h) * dh;
        float maxv = -INFINITY;
        for (int s = 0; s < len; ++s) {
            const float* ks = kh + static_cast<std::size_t>(s) * dh;
#if HM_X86
            float d = fast ? dot_avx2(qh, ks, dh) : dot_scalar(qh, ks, dh);
#else
            float d = dot_scalar(qh, ks, dh);
#endif
            scratch[s] = d * scale;
            if (scratch[s] > maxv) maxv = scratch[s];
        }
        float total = 0.0f;
#if HM_X86
        if (fast) {
            total = exp_sub_avx2(scratch, len, maxv);
        } else
#endif
        {
            for (int s = 0; s < len; ++s) {
                scratch[s] = std::exp(scratch[s] - maxv);
                total += scratch[s];
            }
        }
        for (int d = 0; d < dh; ++d) oh[d] = 0.0f;
        for (int s = 0; s < len; ++s) {
            float p = scratch[s] / total;
            const float* vs = vh + static_cast<std::size_t>(s) * dh;
#if HM_X86
            if (fast) {
                axpy_avx2(p, vs, oh, dh);
                continue;
            }
#endif
            for (int d = 0; d < dh; ++d) oh[d] += p * vs[d];
        }
    }
}

}  // extern "C"
