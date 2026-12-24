#pragma once

/* {
  "責務": { "self_predictive": "自己予測表現（Self-predictive Representation）の純粋な損失部分を提供する。予測の二乗誤差、目標側の指数移動平均（EMA）更新、表現の崩壊検査、時間的一貫性の損失（負のコサイン類似度）、将来結果の交差エントロピーを含む。NNの学習・盤面からの表現抽出・Coreへの接続は含まない（依存: 学習基盤 / Core。#276）" },
  "依存": ["標準ライブラリのみ"]
}
*/

#include <cstddef>
#include <span>

namespace kadoka::self_predictive {

// 目標側EMAの既定の減衰率（大きいほど目標がゆっくり動く）。値の根拠は設計書に書く。確定はNNでの測定後（#276）。
inline constexpr double kDefaultTargetDecay = 0.99;

// 表現の崩壊と判定する分散の既定の下限。確定はNNでの測定後（#276）。
inline constexpr double kDefaultVarianceFloor = 1e-6;

// 確率分布の総和が1からずれてよい許容誤差。浮動小数の丸め誤差だけを許す値で、確定はNNでの測定後（#276）。
inline constexpr double kOutcomeSumTolerance = 1e-6;

/* {
  "責務": { "squared_prediction_error": "予測と目標の差の二乗和を返す（自己予測の損失）" },
  "処理": ["予測と目標の長さが同じか検証する", "成分ごとの差の二乗を足し合わせる"],
  "引数": { "predicted": "予測ベクトル（有限値）", "target": "目標ベクトル（有限値。予測と同じ長さ）" },
  "戻り値": { "loss": "二乗和。0以上" },
  "副作用": {},
  "エラー": { "invalid_argument": "空、長さの不一致、非有限値のいずれか" },
  "補足": ["目標側には勾配を流さない前提で、呼び出し側が目標を定数として渡す"]
}
*/
[[nodiscard]] double squared_prediction_error(std::span<const double> predicted, std::span<const double> target);

/* {
  "責務": { "ema_update": "目標を現在のオンライン値へ指数移動平均で緩やかに追わせる" },
  "処理": ["引数を検証する", "各成分を target = decay * target + (1 - decay) * online で更新する"],
  "引数": { "target": "更新する目標ベクトル（その場で書き換える）", "online": "オンライン側の現在値（target と同じ長さ）", "decay": "減衰率。0以上1以下の有限値。1で目標は動かず、0で目標はオンライン値の複製になる" },
  "戻り値": {},
  "副作用": { "target": "オンライン値へ向けて書き換える" },
  "エラー": { "invalid_argument": "空、長さの不一致、非有限値、decayが範囲外のいずれか。エラー時は target を変えない" },
  "補足": ["既定値は kDefaultTargetDecay（#276）"]
}
*/
void ema_update(std::span<double> target, std::span<const double> online, double decay);

/* {
  "責務": { "mean_dimension_variance": "バッチの表現について、次元ごとの分散の平均を返す（崩壊の指標）" },
  "処理": ["次元数と行数の整合を検証する", "次元ごとの平均を求める", "次元ごとの分散（母分散）を求める", "次元の分散を平均する"],
  "引数": { "representations": "行優先で並べた表現の列（行数 × dimension の長さ）", "dimension": "1表現の次元数（1以上）" },
  "戻り値": { "mean_variance": "次元ごとの分散の平均。0以上" },
  "副作用": {},
  "エラー": { "invalid_argument": "dimensionが0、長さがdimensionの倍数でない、行数が2未満、非有限値のいずれか" },
  "補足": ["分散は母分散（行数で割る）を使う"]
}
*/
[[nodiscard]] double mean_dimension_variance(std::span<const double> representations, std::size_t dimension);

/* {
  "責務": { "is_collapsed": "表現が崩壊しているか（次元の平均分散が下限未満か）を判定する" },
  "処理": ["mean_dimension_variance で平均分散を求める", "下限と比べる"],
  "引数": { "representations": "行優先で並べた表現の列", "dimension": "1表現の次元数", "variance_floor": "分散の下限。0以上の有限値" },
  "戻り値": { "collapsed": "平均分散が下限未満なら true" },
  "副作用": {},
  "エラー": { "invalid_argument": "variance_floorが負・非有限、または mean_dimension_variance のエラー条件のいずれか" },
  "補足": ["既定値は kDefaultVarianceFloor（#276）"]
}
*/
[[nodiscard]] bool is_collapsed(std::span<const double> representations, std::size_t dimension, double variance_floor);

/* {
  "責務": { "temporal_consistency_loss": "予測ベクトルと目標ベクトルの負のコサイン類似度を返す（時間的一貫性の損失。-1で完全一致の向き、1で逆向き）" },
  "処理": ["引数の長さが同じで空でないことを検証する", "内積とノルムを求める", "ノルムが0でないことを検証する", "内積を両ノルムの積で割り、符号を反転する"],
  "引数": { "predicted": "予測ベクトル（有限値。ノルムは0より大きい）", "target": "目標ベクトル（有限値。ノルムは0より大きく、予測と同じ長さ）" },
  "戻り値": { "loss": "負のコサイン類似度。-1以上1以下" },
  "副作用": {},
  "エラー": { "invalid_argument": "空、長さの不一致、非有限値、ノルムが0のいずれか" },
  "補足": ["目標側には勾配を流さない前提で、呼び出し側が目標を定数として渡す", "大きさを無視し向きだけを比べるため、表現のスケールに依らない"]
}
*/
[[nodiscard]] double temporal_consistency_loss(std::span<const double> predicted, std::span<const double> target);

/* {
  "責務": { "future_outcome_cross_entropy": "将来結果の予測分布に対する、目標分布の交差エントロピーを返す（future outcome distribution の損失）" },
  "処理": ["両分布の長さが同じで空でないことを検証する", "各成分が有限で、目標は0以上、予測は正であることを検証する", "両分布の総和が1に近いことを検証する", "目標が正の成分について -target * log(predicted) を足し合わせる"],
  "引数": { "predicted": "予測分布（各成分が正の有限値。総和は1）", "target": "目標分布（各成分が0以上の有限値。総和は1）" },
  "戻り値": { "loss": "交差エントロピー（自然対数）。0以上" },
  "副作用": {},
  "エラー": { "invalid_argument": "空、長さの不一致、非有限値、負の目標、非正の予測、総和が1から外れるのいずれか" },
  "補足": ["総和の許容誤差は kOutcomeSumTolerance（#276）", "結果の種類（勝ち・引き分け・負け等）の並びは呼び出し側が決める"]
}
*/
[[nodiscard]] double future_outcome_cross_entropy(std::span<const double> predicted, std::span<const double> target);

} // namespace kadoka::self_predictive
