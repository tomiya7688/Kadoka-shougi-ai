#pragma once

#include <cstddef>

namespace kadoka::episodic {

// {
//   責務: [dot_scalar: 2つの埋め込みの内積を、基準となる逐次実装で求める],
//   処理: [1: 先頭から順に積を加算する],
//   引数: [a: 先頭要素へのポインタ] [b: 先頭要素へのポインタ] [n: 要素数],
//   戻り値: [内積],
//   補足: [AVX2 版との比較検査の基準。順序が異なるため結果は厳密には一致しない]
// }
float dot_scalar(const float* a, const float* b, std::size_t n);

// {
//   責務: [simd_available: 実行中のCPUがAVX2を使えるかを返す],
//   処理: [1: AVX2対応のビルドかを確認する] [2: 実行CPUの機能を問い合わせる],
//   引数: [],
//   戻り値: [AVX2を使えるならtrue],
//   補足: [x86_64 かつ GCC/Clang 以外では常にfalse]
// }
bool simd_available();

// {
//   責務: [dot_product: 利用可能ならAVX2、そうでなければ逐次実装で内積を求める],
//   処理: [1: simd_availableの結果を一度だけ確定する] [2: 対応する実装へ振り分ける],
//   引数: [a: 先頭要素へのポインタ] [b: 先頭要素へのポインタ] [n: 要素数],
//   戻り値: [内積],
//   補足: [呼び出し元は実装の違いを意識しない]
// }
float dot_product(const float* a, const float* b, std::size_t n);

// {
//   責務: [dot_avx2: AVX2 の8要素並列積和で内積を求める],
//   処理: [1: 8要素ずつ積和を行う] [2: 残りを逐次加算する],
//   引数: [a: 先頭要素へのポインタ] [b: 先頭要素へのポインタ] [n: 要素数],
//   戻り値: [内積],
//   補足: [AVX2 が使えない環境で呼んではならない。dot_product経由で呼ぶこと]
// }
float dot_avx2(const float* a, const float* b, std::size_t n);

} // namespace kadoka::episodic
