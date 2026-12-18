// 神意ゼミの劣等生 ユナの蒸留ホットパス用の SIMD カーネル（Issue #316、D-54）。
// AVX2 版とスカラー版を持ち、実行時に CPU を見て選ぶ。
#ifndef KADOKA_YUNA_SIMD_H
#define KADOKA_YUNA_SIMD_H

#include <cstdint>

extern "C" {

// {
//   "責務": {"yuna_backend": "使われている実装名（avx2 または scalar）を返す"},
//   "処理": ["CPU が AVX2 と FMA を持つかを __builtin_cpu_supports で調べる"],
//   "引数": {},
//   "戻り値": {"name": "avx2 または scalar（NUL 終端の文字列）"}
// }
const char* yuna_backend();

// {
//   "責務": {"yuna_dot_rows": "行ごとの内積 out[i] = sum_j p[i,j] * q[i,j] を計算する"},
//   "処理": ["行ごとに 8 要素ずつ AVX2 の FMA で積和し、端数はスカラーで足す"],
//   "引数": {"p": "n×d の行優先配列", "q": "n×d の行優先配列", "n": "行数", "d": "列数", "out": "長さ n の結果"},
//   "戻り値": {"status": "成功なら 0、引数が不正なら -1"}
// }
int yuna_dot_rows(const float* p, const float* q, int64_t n, int64_t d, float* out);

// {
//   "責務": {"yuna_mix_rows": "K 個の方策行列の重み付き和 out[i,j] = sum_c w[c] * pol[c,i,j] / sum_c w[c] を計算する"},
//   "処理": ["重みを正規化し、各 (c, i) について 8 要素ずつ AVX2 の FMA で out に足す"],
//   "引数": {"w": "長さ K の重み（非負で和が正）", "pol": "K×n×d の配列", "k": "候補数", "n": "行数", "d": "列数", "out": "n×d の結果"},
//   "戻り値": {"status": "成功なら 0、引数が不正なら -1"}
// }
int yuna_mix_rows(const float* w, const float* pol, int64_t k, int64_t n, int64_t d, float* out);

}  // extern "C"

#endif  // KADOKA_YUNA_SIMD_H
