#!/usr/bin/env python3
"""結果分布の表現（categorical と quantile）を、同じ合成データで比べる benchmark と、A/B の勝率区間。

実対局の結果ではなく、決まった seed の合成データだけを使う。
合成データは、同じ平均でも分散や大崩れの形が違う候補を含む。
"""

from __future__ import annotations

import math
import random
from typing import Sequence

from calibration import pinball_loss
from distribution import CategoricalDistribution, QuantileDistribution

# 比較する分位点の水準（#308 で実測後に定める）。
BENCH_LEVELS = (0.1, 0.25, 0.5, 0.75, 0.9)
# categorical の支持点の数（#308 で実測後に定める）。
BENCH_SUPPORT_SIZE = 9
# quantile の代表値の数（#308 で実測後に定める）。
BENCH_QUANTILE_COUNT = 9
# Wilson 区間の z 値（95%）。
WILSON_Z = 1.96


class BenchmarkError(ValueError):
    pass


# {
#   "責務": {"make_synthetic_outcomes": "同じ平均で形の違う結果の値を、seed を固定して作る"},
#   "処理": [
#     "安定型・大崩れ型・引き分け寄り型・大逆転型の 4 種を、決まった比率で混ぜる",
#     "各値を [-1, 1] に収めて返す"
#   ],
#   "引数": {"seed": "乱数の seed", "count": "作る件数（1 以上）"},
#   "戻り値": {"values": "結果の値の列"},
#   "エラー": {"BenchmarkError": "件数が 1 未満のとき送出される"}
# }
def make_synthetic_outcomes(seed: int, count: int) -> list[float]:
    if count < 1:
        raise BenchmarkError("count は 1 以上で指定してください")
    rng = random.Random(seed)
    values: list[float] = []
    for index in range(count):
        kind = index % 4
        if kind == 0:
            value = 0.3 + rng.uniform(-0.05, 0.05)
        elif kind == 1:
            value = 0.6 if rng.random() < 0.7 else -0.9
        elif kind == 2:
            value = 0.0 + rng.uniform(-0.1, 0.1)
        else:
            value = -0.5 if rng.random() < 0.8 else 0.9
        values.append(max(-1.0, min(1.0, value)))
    return values


# {
#   "責務": {"_empirical_quantile": "整列済みの標本から水準 q の経験分位点を線形補間で返す"},
#   "処理": ["位置 q(n-1) を求める", "前後の 2 点を線形補間する"],
#   "引数": {"ordered": "昇順の標本", "q": "水準（0〜1）"},
#   "戻り値": {"value": "経験分位点"}
# }
def _empirical_quantile(ordered: Sequence[float], q: float) -> float:
    position = q * (len(ordered) - 1)
    low = int(math.floor(position))
    high = min(low + 1, len(ordered) - 1)
    weight = position - low
    return ordered[low] * (1.0 - weight) + ordered[high] * weight


# {
#   "責務": {"fit_categorical": "標本を支持点へ最も近い点に寄せ、確率を数えて分布を作る"},
#   "処理": [
#     "[-1, 1] を等間隔の BENCH_SUPPORT_SIZE 点の支持点にする",
#     "各標本を最も近い支持点に割り当てて件数を数える",
#     "件数を総数で割って確率にする"
#   ],
#   "引数": {"samples": "学習用の標本（1 以上）"},
#   "戻り値": {"dist": "CategoricalDistribution"},
#   "エラー": {"BenchmarkError": "標本が空のとき送出される"}
# }
def fit_categorical(samples: Sequence[float]) -> CategoricalDistribution:
    if not samples:
        raise BenchmarkError("標本が空です")
    step = 2.0 / (BENCH_SUPPORT_SIZE - 1)
    support = tuple(-1.0 + step * i for i in range(BENCH_SUPPORT_SIZE))
    counts = [0] * BENCH_SUPPORT_SIZE
    for sample in samples:
        index = min(range(BENCH_SUPPORT_SIZE), key=lambda i: abs(support[i] - sample))
        counts[index] += 1
    total = len(samples)
    return CategoricalDistribution(support, tuple(count / total for count in counts))


# {
#   "責務": {"fit_quantile": "標本の経験分位点を等確率の代表値として分布を作る"},
#   "処理": ["標本を整列し、水準 (i+0.5)/n の経験分位点を求める"],
#   "引数": {"samples": "学習用の標本（1 以上）"},
#   "戻り値": {"dist": "QuantileDistribution"},
#   "エラー": {"BenchmarkError": "標本が空のとき送出される"}
# }
def fit_quantile(samples: Sequence[float]) -> QuantileDistribution:
    if not samples:
        raise BenchmarkError("標本が空です")
    ordered = sorted(samples)
    count = BENCH_QUANTILE_COUNT
    return QuantileDistribution(tuple(_empirical_quantile(ordered, (i + 0.5) / count) for i in range(count)))


# {
#   "責務": {"benchmark_representations": "同じ学習・評価データで 2 つの表現を比べる"},
#   "処理": [
#     "両表現を学習データから作る",
#     "評価データの各値について、水準ごとの pinball 損失の平均を求める",
#     "期待値の絶対誤差の平均を求める"
#   ],
#   "引数": {"train": "学習用の値", "test": "評価用の値"},
#   "戻り値": {"scores": "表現名から {mean_pinball_loss, expected_value_abs_error_per_outcome} の辞書"},
#   "エラー": {"BenchmarkError": "学習・評価のどちらかが空のとき送出される"}
# }
def benchmark_representations(train: Sequence[float], test: Sequence[float]) -> dict[str, dict[str, float]]:
    if not test:
        raise BenchmarkError("評価用の値が空です")
    models = {"categorical": fit_categorical(train), "quantile": fit_quantile(train)}
    scores: dict[str, dict[str, float]] = {}
    for name, model in models.items():
        pinball_total = 0.0
        for actual in test:
            for level in BENCH_LEVELS:
                pinball_total += pinball_loss(level, model.quantile(level), actual)
        pinball_mean = pinball_total / (len(test) * len(BENCH_LEVELS))
        mae = sum(abs(model.mean() - actual) for actual in test) / len(test)
        scores[name] = {"mean_pinball_loss": pinball_mean, "expected_value_abs_error_per_outcome": mae}
    return scores


# {
#   "責務": {"wilson_interval": "勝率（引き分けは 0.5 勝として数える）の Wilson 区間を返す"},
#   "処理": ["勝数と対局数から中心と幅を求める", "下限と上限を 0〜1 に収める"],
#   "引数": {"wins": "勝数（0.5 刻みの引き分けを含む、0 以上）", "games": "対局数（1 以上）"},
#   "戻り値": {"interval": "(下限, 上限) の組"},
#   "エラー": {"BenchmarkError": "勝数・対局数が範囲外のとき送出される"}
# }
def wilson_interval(wins: float, games: int) -> tuple[float, float]:
    if games < 1 or not 0.0 <= wins <= games:
        raise BenchmarkError("勝数は 0 以上で対局数以下、対局数は 1 以上で指定してください")
    rate = wins / games
    z2 = WILSON_Z * WILSON_Z
    denom = 1.0 + z2 / games
    center = (rate + z2 / (2 * games)) / denom
    half = WILSON_Z * math.sqrt(rate * (1.0 - rate) / games + z2 / (4 * games * games)) / denom
    return (max(0.0, center - half), min(1.0, center + half))
