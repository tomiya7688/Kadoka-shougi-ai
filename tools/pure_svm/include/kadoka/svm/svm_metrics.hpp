#pragma once

#include "kadoka/svm/svm_model.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::shogi::svm {

/*
{
  "責務": { "p95_nearest_rank": "着手時間などの標本から 95 パーセンタイルを最近傍順位法で求める。p95 着手時間の記録に使う" },
  "処理": [
    "標本を昇順に並べ、順位 ceil(0.95 × 件数) 番目の値を返す",
    "件数が 1 件なら、その値を返す"
  ],
  "引数": { "samples": "計測値の標本（非負の秒またはミリ秒）" },
  "戻り値": { "p95": "95 パーセンタイルの値" },
  "副作用": { "状態": "なし。引数は変更しない" },
  "エラー": { "std::invalid_argument": "標本が空のとき、または NaN を含むとき" }
}
*/
[[nodiscard]] double p95_nearest_rank(const std::vector<double>& samples);

/*
{
  "責務": { "model_memory_bytes": "SvmModel が保持する数値配列の大きさをバイト数で見積もる。メモリ使用量の記録に使う" },
  "処理": [
    "標準化器の平均・尺度、重み、双対係数、support vector の要素数に double のサイズを掛けて合計する",
    "SvmModel 本体の sizeof と、support vector の外側配列の要素数に std::vector のサイズを加える"
  ],
  "引数": { "model": "見積もる学習済みモデル" },
  "戻り値": { "bytes": "保持する配列の概算のバイト数。確保した余白（capacity）は含まない" },
  "副作用": { "状態": "なし" }
}
*/
[[nodiscard]] std::size_t model_memory_bytes(const SvmModel& model) noexcept;

} // namespace kadoka::shogi::svm
