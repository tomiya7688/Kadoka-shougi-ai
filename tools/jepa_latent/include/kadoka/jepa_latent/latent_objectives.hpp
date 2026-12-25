#pragma once

/* {"責務": "JEPA型潜在表現学習AI（Issue #551）の数式部品を提供する。EMA教師の更新、潜在予測損失、表現崩壊の統計（分散の下限と共分散の非対角成分）を計算する", "依存": [], "補足": "Core・学習基盤・エンコーダに依存しない純粋な数値計算。エンコーダ・予測器・学習ループは依存先（#302、#505）が未実装のため含まない"} */

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::jepa_latent {

/* {"責務": "kDefaultEmaDecay: EMA教師の既定の減衰率", "補足": "仮の値（#551）。本文に根拠が無いため、学習の実験で決め直す"} */
inline constexpr double kDefaultEmaDecay = 0.996; // 仮の値（#551）

/* {"責務": "kDefaultVarianceFloor: 分散の下限 γ の既定値", "補足": "仮の値（#551）。本文に根拠が無いため、学習の実験で決め直す"} */
inline constexpr double kDefaultVarianceFloor = 1.0; // 仮の値（#551）

/* {"責務": "kVarianceEpsilon: 標準偏差を計算する時に足す数値安定化の定数", "補足": "仮の値（#551）。分散が0の時にも平方根の微分を有限に保つための値で、意味のある性能値ではない"} */
inline constexpr double kVarianceEpsilon = 1e-4; // 仮の値（#551）

/* {"責務": "CollapseStats: 表現崩壊の検査の結果を保持する", "フィールド": {"variance_hinge": "各次元の max(0, γ − 標準偏差) の平均（0なら全次元で分散が下限以上）", "covariance_penalty": "共分散行列の非対角成分の二乗和を次元数で割った値（0なら次元間の相関が無い）", "stddev": "各次元の標準偏差（分散 + kVarianceEpsilon の平方根）"}} */
struct CollapseStats {
    double variance_hinge = 0.0;
    double covariance_penalty = 0.0;
    std::vector<double> stddev{};
};

/* {"責務": "ema_update: EMA教師の重みを online の重みへ近づける", "処理": ["1: 両者の長さが等しく、decay が 0 以上 1 以下であることを検査する", "2: 各成分を target = decay * target + (1 - decay) * online で更新する"], "引数": {"target": "更新する教師の重み（その場で書き換える）", "online": "参照する online の重み", "decay": "減衰率（0以上1以下）"}, "戻り値": {}, "副作用": "target を書き換える", "エラー": "長さが違う、または decay が範囲外なら std::invalid_argument", "補足": "教師への勾配は流さない。呼び出し側が勾配を止める責任を持つ"} */
void ema_update(std::span<double> target, std::span<const double> online, double decay);

/* {"責務": "prediction_loss: 予測の潜在表現と目標の潜在表現の二乗誤差の和を計算する", "処理": ["1: 両者の長さが等しいことを検査する", "2: 成分ごとの差の二乗を足す"], "引数": {"predicted": "予測 ẑ の潜在表現", "target": "目標 z の潜在表現（定数として扱う）"}, "戻り値": {"loss": "二乗誤差の和"}, "副作用": "なし", "エラー": "長さが違えば std::invalid_argument", "補足": "sg（勾配を止める操作）は呼び出し側で行う。target は読み取るだけで勾配の対象にしない"} */
double prediction_loss(std::span<const double> predicted, std::span<const double> target);

/* {"責務": "collapse_statistics: 同じ次元のベクトル群から、表現崩壊の検査の統計を計算する", "処理": ["1: 行数が2以上、次元が1以上、各行の長さが同じで値が有限であることを検査する", "2: 次元ごとの平均を引き、不偏共分散（行数 - 1 で割る）を求める", "3: 各次元の標準偏差を sqrt(分散 + kVarianceEpsilon) で求める", "4: 分散の下限 gamma との差の正の部分の平均を求める", "5: 非対角成分の二乗和を次元数で割る"], "引数": {"batch": "行がサンプル、列が潜在次元の行列", "gamma": "分散の下限 γ（0以上）"}, "戻り値": {"stats": "CollapseStats（分散の下限の違反量、共分散の罰則、標準偏差）"}, "副作用": "なし", "エラー": "行数不足、次元0、長さの不一致、非有限値、gamma が負なら std::invalid_argument", "補足": "次元数の二乗の記憶領域を使う。VICReg 型の正則化の項に対応する"} */
CollapseStats collapse_statistics(const std::vector<std::vector<double>>& batch, double gamma);

} // namespace kadoka::jepa_latent
