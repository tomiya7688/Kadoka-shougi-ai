"""Expert Iteration の教師目標を作る。探索結果を soft target にし、Full の手は信頼度で重み付けして混ぜる。"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Optional, Sequence

import numpy as np


# {
#   "責務": {"ExitTarget": "1 局面分の教師目標（方策の確率分布・価値・Full 手の重み）を表す"},
#   "フィールド": {
#     "pi": "方策の確率分布（合計 1、非負。探索の soft target と Full 手の one-hot を混ぜた値）",
#     "v": "価値目標（-1 以上 1 以下）",
#     "observed_weight": "Full 手（観測ラベル）に与えた重み（0 以上 max_observed_weight 以下）"
#   }
# }
@dataclass(frozen=True)
class ExitTarget:
    pi: np.ndarray
    v: float
    observed_weight: float


# {
#   "責務": {"search_policy_target": "探索の候補評価値（cp）から softmax の方策目標を作る"},
#   "処理": [
#     "評価値を温度 temperature_cp で割り、最大値を引いて数値を安定させる",
#     "exp を取って正規化し、合計 1 の確率分布にする"
#   ],
#   "引数": {
#     "scores_cp": "候補手ごとの評価値（cp）。並びは方策の次元と揃える",
#     "temperature_cp": "温度（cp、0 より大きい）。大きいほど評価差が小さく見える。既定 100 は、評価差 100cp で重みが約 e 倍になる設定"
#   },
#   "戻り値": {"pi": "候補ごとの確率分布（float64、合計 1）"},
#   "エラー": {"ValueError": "候補が空、評価値が有限でない、温度が 0 以下のいずれか"},
#   "補足": ["温度は既定値のまま決め打ちせず、学習の検証で調整する対象とする"]
# }
def search_policy_target(scores_cp: Sequence[float], temperature_cp: float = 100.0) -> np.ndarray:
    scores = np.asarray(scores_cp, dtype=np.float64)
    if scores.ndim != 1 or scores.size == 0:
        raise ValueError("候補評価値は 1 次元で 1 つ以上必要です")
    if not np.all(np.isfinite(scores)):
        raise ValueError("候補評価値は有限な数である必要があります")
    if not temperature_cp > 0.0:
        raise ValueError("temperature_cp は 0 より大きい必要があります")
    logits = (scores - scores.max()) / temperature_cp
    weights = np.exp(logits)
    return weights / weights.sum()


# {
#   "責務": {"visit_policy_target": "探索の訪問回数から、温度つきの方策目標を作る（AlphaZero 系の方策目標と同じ形）"},
#   "処理": [
#     "訪問回数を 1/temperature 乗する",
#     "合計で割って確率分布にする"
#   ],
#   "引数": {
#     "visits": "候補手ごとの訪問回数（0 以上）",
#     "temperature": "温度（0 より大きい）。1 は訪問回数の比率そのもの、0 に近づくと最多訪問の手へ寄る"
#   },
#   "戻り値": {"pi": "候補ごとの確率分布（float64、合計 1）"},
#   "エラー": {"ValueError": "訪問回数が空・負・有限でない、全て 0、温度が 0 以下のいずれか"}
# }
def visit_policy_target(visits: Sequence[float], temperature: float = 1.0) -> np.ndarray:
    counts = np.asarray(visits, dtype=np.float64)
    if counts.ndim != 1 or counts.size == 0:
        raise ValueError("訪問回数は 1 次元で 1 つ以上必要です")
    if not np.all(np.isfinite(counts)) or np.any(counts < 0.0):
        raise ValueError("訪問回数は 0 以上の有限な数である必要があります")
    if not temperature > 0.0:
        raise ValueError("temperature は 0 より大きい必要があります")
    if counts.sum() <= 0.0:
        raise ValueError("訪問回数の合計が 0 のため分布を作れません")
    powered = np.power(counts, 1.0 / temperature)
    return powered / powered.sum()


# {
#   "責務": {"value_target_from_cp": "評価値（cp）を tanh の価値目標（-1 以上 1 以下）に換算する"},
#   "処理": ["評価値を scale_cp で割り、tanh を取る"],
#   "引数": {
#     "score_cp": "評価値（cp、有限な数）。手番側から見た値",
#     "scale_cp": "換算の幅（cp、0 より大きい）。既定 600 は、価値ヘッドの tanh 出力に合わせた換算の初期値"
#   },
#   "戻り値": {"v": "価値目標（-1 以上 1 以下）"},
#   "エラー": {"ValueError": "評価値が有限でない、または換算の幅が 0 以下"},
#   "補足": ["詰みの評価値は呼び出し側で有限な大きい値に置き換えてから渡す"]
# }
def value_target_from_cp(score_cp: float, scale_cp: float = 600.0) -> float:
    if not math.isfinite(score_cp):
        raise ValueError("評価値は有限な数である必要があります")
    if not scale_cp > 0.0:
        raise ValueError("scale_cp は 0 より大きい必要があります")
    return math.tanh(score_cp / scale_cp)


# {
#   "責務": {"build_exit_target": "探索の soft target と Full 手の観測ラベルを、信頼度で重み付けして 1 局面の教師目標にする"},
#   "処理": [
#     "信頼度が min_confidence 未満、または観測手がなければ Full 手の重みを 0 にする",
#     "それ以外は Full 手の重みを min(信頼度, max_observed_weight) にする",
#     "方策は探索の分布を (1 - 重み) 倍し、Full 手の one-hot を重み倍して足す",
#     "価値は探索の価値と Full 手の価値を同じ重みで混ぜる（Full 手の価値がなければ探索の価値のみ）"
#   ],
#   "引数": {
#     "search_pi": "探索由来の方策分布（合計 1、非負）",
#     "search_v": "探索由来の価値目標（-1 以上 1 以下）",
#     "observed_index": "Full 手の方策上の添字（なければ None）",
#     "observed_v": "Full の評価から作った価値目標（なければ None）",
#     "confidence": "信頼度（0 以上 1 以下）。ConfidenceScorer の結果を渡す",
#     "max_observed_weight": "Full 手に与える重みの上限（0 以上 1 以下）。外部由来の記録は低く抑える",
#     "min_confidence": "この値未満の信頼度では Full 手を教師に使わない（0 以上 1 以下）"
#   },
#   "戻り値": {"target": "ExitTarget（pi、v、observed_weight）"},
#   "エラー": {"ValueError": "分布が合計 1 でない、添字が範囲外、信頼度や上限が範囲外のいずれか"},
#   "補足": [
#     "Full 手を絶対正解にしないため、重みは上限を超えない",
#     "信頼度が低い Full 手は捨てず、探索の分布だけで学習する"
#   ]
# }
def build_exit_target(
    search_pi: Sequence[float],
    search_v: float,
    observed_index: Optional[int],
    observed_v: Optional[float],
    confidence: float,
    max_observed_weight: float = 0.5,
    min_confidence: float = 0.5,
) -> ExitTarget:
    pi = np.asarray(search_pi, dtype=np.float64)
    if pi.ndim != 1 or pi.size == 0 or np.any(pi < 0.0) or not np.isclose(pi.sum(), 1.0):
        raise ValueError("search_pi は 1 次元・非負・合計 1 の分布である必要があります")
    if not (math.isfinite(search_v) and -1.0 <= search_v <= 1.0):
        raise ValueError("search_v は -1 以上 1 以下である必要があります")
    if not 0.0 <= confidence <= 1.0:
        raise ValueError("confidence は 0 以上 1 以下である必要があります")
    if not 0.0 <= max_observed_weight <= 1.0:
        raise ValueError("max_observed_weight は 0 以上 1 以下である必要があります")
    if not 0.0 <= min_confidence <= 1.0:
        raise ValueError("min_confidence は 0 以上 1 以下である必要があります")
    if observed_index is not None and not 0 <= observed_index < pi.size:
        raise ValueError("observed_index が方策の次元の範囲外です")
    if observed_v is not None and not (math.isfinite(observed_v) and -1.0 <= observed_v <= 1.0):
        raise ValueError("observed_v は -1 以上 1 以下である必要があります")

    # 信頼度が低い、または観測手がないときは Full 手を使わず、探索の分布だけにする。
    use_observed = observed_index is not None and confidence >= min_confidence
    weight = min(confidence, max_observed_weight) if use_observed else 0.0

    mixed = (1.0 - weight) * pi
    if weight > 0.0:
        mixed[observed_index] += weight
    v = search_v
    if weight > 0.0 and observed_v is not None:
        v = (1.0 - weight) * search_v + weight * observed_v
    return ExitTarget(pi=mixed, v=float(v), observed_weight=float(weight))
