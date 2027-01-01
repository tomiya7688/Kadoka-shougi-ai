#pragma once

/*
{
  "責務": { "dynamic_distance": "特徴量ベクトルと埋め込みの距離、多手先読みの割引和、成分寄与の偏りを、盤面に依らない純粋関数として提供する" },
  "補足": [
    "入力はすべて呼び出し側が与える数値。盤面からの特徴量（#217）や学習済み埋め込みには依存しない",
    "既定の割引率は仮の値。実測後に決める。#359"
  ]
}
*/

#include <span>

namespace kadoka::dynamic_machine {

// 多手先読みの既定の割引率。0以上1以下の仮の値。#359
inline constexpr double kDefaultCascadeGamma = 0.5;

/*
{
  "責務": { "weighted_l1_distance": "2つの特徴量ベクトルの重み付き L1 距離（公式の既定の距離）を計算する" },
  "処理": [
    "両ベクトルと重みの長さが一致することを確かめる",
    "重みと値が有限であり、重みが負でないことを確かめる",
    "sum_i w_i * |after_i - before_i| を返す"
  ],
  "引数": {
    "before": "着手前の特徴量ベクトル",
    "after": "着手後の特徴量ベクトル",
    "weights": "成分ごとの非負の重み"
  },
  "戻り値": { "distance": "重み付き L1 距離（0以上）" },
  "エラー": { "std::invalid_argument": "長さの不一致、非有限の値、負の重みのとき" }
}
*/
[[nodiscard]] double weighted_l1_distance(std::span<const double> before, std::span<const double> after,
                                          std::span<const double> weights);

/*
{
  "責務": { "weighted_l2_distance": "2つの特徴量ベクトルの重み付き L2 距離を計算する（比較候補）" },
  "処理": [
    "入力の検証は weighted_l1_distance と同じ",
    "sqrt(sum_i w_i * (after_i - before_i)^2) を返す"
  ],
  "引数": {
    "before": "着手前の特徴量ベクトル",
    "after": "着手後の特徴量ベクトル",
    "weights": "成分ごとの非負の重み"
  },
  "戻り値": { "distance": "重み付き L2 距離（0以上）" },
  "エラー": { "std::invalid_argument": "長さの不一致、非有限の値、負の重みのとき" }
}
*/
[[nodiscard]] double weighted_l2_distance(std::span<const double> before, std::span<const double> after,
                                          std::span<const double> weights);

/*
{
  "責務": { "cosine_change_distance": "2つの特徴量ベクトルの向きの変化（1 - コサイン類似度）を計算する（比較候補）" },
  "処理": [
    "長さが一致し、値が有限であることを確かめる",
    "両方がゼロベクトルなら 0 を返す（変化なし）",
    "片方だけがゼロベクトルなら 1 を返す（cos を 0 とみなし、直交と同じ扱いにする）。#359",
    "それ以外は 1 - dot / (|before| * |after|) を返し、丸め誤差で [-1, 1] を外れた cos は端に丸める"
  ],
  "引数": {
    "before": "着手前の特徴量ベクトル",
    "after": "着手後の特徴量ベクトル"
  },
  "戻り値": { "distance": "コサイン変化量（0以上2以下）" },
  "エラー": { "std::invalid_argument": "長さの不一致、非有限の値のとき" }
}
*/
[[nodiscard]] double cosine_change_distance(std::span<const double> before, std::span<const double> after);

/*
{
  "責務": { "latent_distance": "学習済み埋め込み z(s) と z(s') の L2 距離 ||z(s') - z(s)|| を計算する（研究 preset の距離）" },
  "処理": [
    "両ベクトルが同じ次元で、空でないことを確かめる",
    "値が有限であることを確かめる",
    "sqrt(sum_i (after_i - before_i)^2) を返す"
  ],
  "引数": {
    "z_before": "着手前の埋め込みベクトル",
    "z_after": "着手後の埋め込みベクトル"
  },
  "戻り値": { "distance": "ユークリッド距離（0以上）" },
  "補足": ["埋め込みモデルの学習は含まない。モデルの仕様は #505 で定める"],
  "エラー": { "std::invalid_argument": "次元の不一致、空、非有限の値のとき" }
}
*/
[[nodiscard]] double latent_distance(std::span<const double> z_before, std::span<const double> z_after);

/*
{
  "責務": { "dynamic_cascade": "即時の変化量と、相手応手後の期待変化量の割引和（DynamicCascade）を計算する" },
  "処理": [
    "gamma が 0 以上 1 以下の有限値であることを確かめる",
    "全ての値が有限であることを確かめる",
    "immediate + sum_k gamma^k * replies[k-1]（k = 1..n）を返す"
  ],
  "引数": {
    "immediate": "着手直後の BoardDelta",
    "replies": "1手ごとに先の期待 BoardDelta の列（先頭は着手の1手後の応手後の値）",
    "gamma": "割引率（0 以上 1 以下）"
  },
  "戻り値": { "cascade": "割引和（replies が空なら immediate と同じ）" },
  "補足": ["相手応手のモデルは含まない。replies は呼び出し側が与える。モデルと既定の深さは #505 で定める"],
  "エラー": { "std::invalid_argument": "gamma の範囲外、非有限の値のとき" }
}
*/
[[nodiscard]] double dynamic_cascade(double immediate, std::span<const double> replies, double gamma);

/*
{
  "責務": { "dominant_share": "成分寄与の合計のうち、最大の成分が占める割合を返す（材料だけへの偏りの検査に使う）" },
  "処理": [
    "値が有限で負でないことを確かめる",
    "合計が 0 なら 0 を返す",
    "max_i c_i / sum_i c_i を返す"
  ],
  "引数": { "contributions": "成分ごとの重み付き寄与（非負）" },
  "戻り値": { "share": "最大成分の占める割合（0以上1以下）" },
  "エラー": { "std::invalid_argument": "非有限の値、負の値のとき" }
}
*/
[[nodiscard]] double dominant_share(std::span<const double> contributions);

} // namespace kadoka::dynamic_machine
