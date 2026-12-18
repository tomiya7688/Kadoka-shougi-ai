#!/usr/bin/env python3
"""予測勝率と分位点が実際の結果とどれだけ合っているか（校正）を測る指標の集まり。

予測の版（model_version）と校正の版（calibration_version）は別に管理する。
校正の指標は汎用部品で、特定の AI の名前や重みに依存しない。
"""

from __future__ import annotations

import math
from typing import Sequence

# 校正の版。モデルの版とは独立に上げる。
CALIBRATION_VERSION = "calibration-v1"
# log(0) を避けるための確率の下限（数値の安全のため。0 の予測は下限へ丸める）。
LOG_LOSS_EPS = 1e-15
# ECE の既定の bin 数（#308 で実測後に定める）。
DEFAULT_ECE_BINS = 10
# 許される結果の値（負け 0、引き分け 0.5、勝ち 1）。
VALID_OUTCOMES = (0.0, 0.5, 1.0)


class CalibrationError(ValueError):
    pass


# {
#   "責務": {"_check_pairs": "予測と結果の組が指標を計算できる形か検査する"},
#   "処理": ["長さが一致し 1 以上か検査する", "予測が 0〜1 の有限な数か検査する", "結果が 0・0.5・1 のいずれかか検査する"],
#   "引数": {"probs": "予測勝率の列", "outcomes": "実際の結果の列（負け 0、引き分け 0.5、勝ち 1）"},
#   "エラー": {"CalibrationError": "形式が不正なとき送出される"}
# }
def _check_pairs(probs: Sequence[float], outcomes: Sequence[float]) -> None:
    if len(probs) == 0 or len(probs) != len(outcomes):
        raise CalibrationError("probs と outcomes は同じ長さで 1 以上必要です")
    for prob in probs:
        if not isinstance(prob, (int, float)) or not math.isfinite(prob) or not 0.0 <= prob <= 1.0:
            raise CalibrationError("予測勝率は 0 以上 1 以下の有限な数で指定してください")
    for outcome in outcomes:
        if outcome not in VALID_OUTCOMES:
            raise CalibrationError("結果は 0（負け）、0.5（引き分け）、1（勝ち）のいずれかで指定してください")


# {
#   "責務": {"brier_score": "予測勝率と結果の二乗誤差の平均（Brier スコア）を返す"},
#   "処理": ["組ごとの (予測 - 結果)^2 を平均する"],
#   "引数": {"probs": "予測勝率の列", "outcomes": "実際の結果の列"},
#   "戻り値": {"score": "Brier スコア（小さいほど良い）"},
#   "エラー": {"CalibrationError": "形式が不正なとき送出される"}
# }
def brier_score(probs: Sequence[float], outcomes: Sequence[float]) -> float:
    _check_pairs(probs, outcomes)
    return sum((p - o) ** 2 for p, o in zip(probs, outcomes)) / len(probs)


# {
#   "責務": {"log_loss": "二値の対数損失を、引き分けを 0.5 の重みで含めて返す"},
#   "処理": [
#     "予測を LOG_LOSS_EPS から 1 - LOG_LOSS_EPS に丸める",
#     "結果 o のとき -(o log p + (1 - o) log(1 - p)) を組ごとに求めて平均する"
#   ],
#   "引数": {"probs": "予測勝率の列", "outcomes": "実際の結果の列"},
#   "戻り値": {"loss": "対数損失（小さいほど良い）"},
#   "エラー": {"CalibrationError": "形式が不正なとき送出される"}
# }
def log_loss(probs: Sequence[float], outcomes: Sequence[float]) -> float:
    _check_pairs(probs, outcomes)
    total = 0.0
    for prob, outcome in zip(probs, outcomes):
        clipped = min(max(prob, LOG_LOSS_EPS), 1.0 - LOG_LOSS_EPS)
        total += -(outcome * math.log(clipped) + (1.0 - outcome) * math.log(1.0 - clipped))
    return total / len(probs)


# {
#   "責務": {"expected_calibration_error": "予測勝率を bin に分け、予測平均と結果平均の差の重み付き平均を返す"},
#   "処理": [
#     "予測を等間隔の bin に振り分ける（1.0 は最後の bin に入れる）",
#     "空でない bin ごとに |予測平均 - 結果平均| を求める",
#     "件数の割合で重み付けして足す"
#   ],
#   "引数": {"probs": "予測勝率の列", "outcomes": "実際の結果の列", "bins": "bin の数（1 以上）"},
#   "戻り値": {"ece": "ECE（0 以上。小さいほど校正が良い）"},
#   "エラー": {"CalibrationError": "形式や bins が不正なとき送出される"}
# }
def expected_calibration_error(
    probs: Sequence[float], outcomes: Sequence[float], bins: int = DEFAULT_ECE_BINS
) -> float:
    _check_pairs(probs, outcomes)
    if bins < 1:
        raise CalibrationError("bins は 1 以上で指定してください")
    sums_prob = [0.0] * bins
    sums_outcome = [0.0] * bins
    counts = [0] * bins
    for prob, outcome in zip(probs, outcomes):
        index = min(int(prob * bins), bins - 1)
        sums_prob[index] += prob
        sums_outcome[index] += outcome
        counts[index] += 1
    total = len(probs)
    ece = 0.0
    for index in range(bins):
        if counts[index] == 0:
            continue
        mean_prob = sums_prob[index] / counts[index]
        mean_outcome = sums_outcome[index] / counts[index]
        ece += counts[index] / total * abs(mean_prob - mean_outcome)
    return ece


# {
#   "責務": {"quantile_coverage": "各水準の分位点が実際の値を上回った割合（被覆率）を返す"},
#   "処理": [
#     "各サンプルの水準 q の予測値以下に実際の値がある割合を数える",
#     "水準ごとに 被覆率 と 水準との差 を返す"
#   ],
#   "引数": {
#     "levels": "水準の列（0 より大きく 1 未満）",
#     "predicted": "サンプルごとに、水準の順に並んだ予測分位点の列",
#     "actuals": "サンプルごとの実際の値"
#   },
#   "戻り値": {"coverage": "水準から {coverage: 被覆率, error: |被覆率 - 水準|} の辞書"},
#   "エラー": {"CalibrationError": "長さや水準が不正なとき送出される"}
# }
def quantile_coverage(
    levels: Sequence[float], predicted: Sequence[Sequence[float]], actuals: Sequence[float]
) -> dict[float, dict[str, float]]:
    if len(actuals) == 0 or len(predicted) != len(actuals):
        raise CalibrationError("predicted と actuals は同じ長さで 1 以上必要です")
    for level in levels:
        if not 0.0 < level < 1.0:
            raise CalibrationError("水準は 0 より大きく 1 未満で指定してください")
    result: dict[float, dict[str, float]] = {}
    for index, level in enumerate(levels):
        covered = 0
        for quantiles, actual in zip(predicted, actuals):
            if len(quantiles) != len(levels):
                raise CalibrationError("予測分位点の数は水準の数と一致させてください")
            if actual <= quantiles[index]:
                covered += 1
        coverage = covered / len(actuals)
        result[level] = {"coverage": coverage, "error": abs(coverage - level)}
    return result


# {
#   "責務": {"pinball_loss": "水準 q の分位点予測に対する pinball 損失を返す"},
#   "処理": ["実際の値が予測以上なら q (a - p)、未満なら (1 - q)(p - a) を返す"],
#   "引数": {"level": "水準 q", "predicted": "予測分位点", "actual": "実際の値"},
#   "戻り値": {"loss": "pinball 損失（0 以上）"}
# }
def pinball_loss(level: float, predicted: float, actual: float) -> float:
    if actual >= predicted:
        return level * (actual - predicted)
    return (1.0 - level) * (predicted - actual)
