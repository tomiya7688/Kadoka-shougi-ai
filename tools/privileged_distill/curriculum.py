"""Teacher Gap 対策: 教師と生徒の能力差に合わせ、target の難易度・温度・混合を段階的に決める（Issue #316）。

「授業が難しすぎて何も学べない」を避けるため、生徒が観測から予測できる量（predictability）を測り、
予測できない成分（irreducible uncertainty）は生徒に断定させず不確実性として扱います。
"""

from __future__ import annotations

from typing import List, Sequence

import numpy as np


# {
#   "責務": {"irreducible_uncertainty": "観測から教師の価値を予測できない割合（1 - 決定係数）を返す"},
#   "処理": ["リッジ回帰で観測 x から教師価値 y を予測し、残差の分散比を返す"],
#   "引数": {"x": "観測（N, D）", "y": "教師の値（N,）", "ridge": "正則化の強さ"},
#   "戻り値": {"ratio": "0 から 1（1 なら全く予測できない）"},
#   "エラー": {"ValueError": "行数が一致しない、または行が無い"}
# }
def irreducible_uncertainty(x: np.ndarray, y: np.ndarray, ridge: float = 1e-3) -> float:
    if x.shape[0] != y.shape[0] or x.shape[0] == 0:
        raise ValueError("x と y の行数が一致しない、または行が無い")
    xb = np.concatenate([x, np.ones((x.shape[0], 1))], axis=1).astype(np.float64)
    a = xb.T @ xb + ridge * np.eye(xb.shape[1])
    coef = np.linalg.solve(a, xb.T @ y.astype(np.float64))
    residual = y - xb @ coef
    total = float(((y - y.mean()) ** 2).sum())
    if total <= 1e-12:
        return 0.0
    return float(min(1.0, max(0.0, float((residual**2).sum()) / total)))


# {
#   "責務": {"capacity_mask": "生徒の能力に対して難しすぎる target を除く（capacity-aware target filtering）"},
#   "処理": ["難易度が能力以下の行を True にする"],
#   "引数": {"difficulty": "難易度（N,）", "capacity": "生徒の能力（0 から 1 の閾値）"},
#   "戻り値": {"mask": "残す行の真偽値"}
# }
def capacity_mask(difficulty: np.ndarray, capacity: float) -> np.ndarray:
    if not 0.0 <= capacity <= 1.0:
        raise ValueError("能力は 0 から 1 です")
    return np.asarray(difficulty, dtype=np.float64) <= capacity


# {
#   "責務": {"progressive_masks": "易しい順に段を増やす段階の行マスクを作る（progressive target difficulty）"},
#   "処理": ["難易度の昇順に、段 k で先頭 k/n の割合を残すマスクを作る"],
#   "引数": {"difficulty": "難易度（N,）", "n_stages": "段の数（1 以上）"},
#   "戻り値": {"masks": "段ごとの真偽値配列の列（段が進むほど True が増える）"}
# }
def progressive_masks(difficulty: np.ndarray, n_stages: int) -> List[np.ndarray]:
    if n_stages < 1:
        raise ValueError("段の数は 1 以上です")
    d = np.asarray(difficulty, dtype=np.float64)
    order = np.argsort(d, kind="stable")
    masks: List[np.ndarray] = []
    for k in range(1, n_stages + 1):
        keep = int(np.ceil(len(d) * k / n_stages))
        mask = np.zeros(len(d), dtype=bool)
        mask[order[:keep]] = True
        masks.append(mask)
    return masks


# {
#   "責務": {"temperature_schedule": "段ごとの温度（段が進むほど教師の鋭さを上げる）を返す"},
#   "処理": ["初期温度に減衰率の段乗を掛ける"],
#   "引数": {"t0": "初期温度（正）", "stage": "段の番号（0 始まり）", "decay": "減衰率（0 より大きく 1 以下）"},
#   "戻り値": {"temperature": "温度"}
# }
def temperature_schedule(t0: float, stage: int, decay: float) -> float:
    if t0 <= 0 or not 0.0 < decay <= 1.0 or stage < 0:
        raise ValueError("温度・減衰率・段の値が不正です")
    return float(t0 * (decay**stage))


# {
#   "責務": {"assistant_mix": "中間教師（assistant）と本教師の方策を重み付きで混ぜる（staged model compression）"},
#   "処理": ["重み alpha で線形に混ぜ、和 1 に正規化する"],
#   "引数": {"assistant": "中間教師の方策", "teacher": "本教師の方策", "alpha": "本教師の重み（0 から 1）"},
#   "戻り値": {"policy": "混合方策（和 1）"}
# }
def assistant_mix(assistant: np.ndarray, teacher: np.ndarray, alpha: float) -> np.ndarray:
    if not 0.0 <= alpha <= 1.0:
        raise ValueError("alpha は 0 から 1 です")
    mixed = (1.0 - alpha) * np.asarray(assistant, dtype=np.float64) + alpha * np.asarray(teacher, dtype=np.float64)
    return mixed / mixed.sum()


__all__: Sequence[str] = ["irreducible_uncertainty", "capacity_mask", "progressive_masks", "temperature_schedule", "assistant_mix"]
