"""Expert Iteration で、生徒（apprentice）の方策を次の探索の prior に変換する純粋関数を置く。"""

from __future__ import annotations

import math
from typing import Sequence

import numpy as np


# {
#   "責務": {"guided_search_prior": "生徒の方策を合法手だけに絞り、次の探索の prior 分布にする"},
#   "処理": [
#     "方策と合法手マスクの次元が一致し、1 次元・非負・有限であることを確かめる",
#     "合法手の位置だけ生徒の確率を残し、他を 0 にする",
#     "残った合計で割って合計 1 の分布にする"
#   ],
#   "引数": {
#     "apprentice_pi": "生徒の方策分布（非負、有限。合計は 1 でなくてよい）",
#     "legal_mask": "合法手の位置を True にした配列（方策と同じ次元）"
#   },
#   "戻り値": {"prior": "合法手上の prior 分布（float64、合計 1、非合法手は 0）"},
#   "エラー": {
#     "ValueError": "次元が一致しない、方策が負や有限でない、合法手がない、または合法手の確率の合計が 0 のいずれか"
#   },
#   "補足": [
#     "混合の重みや一様分布との混ぜ方は仕様が決まっていないため、この関数では決めない（Issue #233 の未決事項）",
#     "探索側へ prior を渡す経路は未実装のため、この関数の戻り値は現時点では呼び出されない"
#   ]
# }
def guided_search_prior(apprentice_pi: Sequence[float], legal_mask: Sequence[bool]) -> np.ndarray:
    pi = np.asarray(apprentice_pi, dtype=np.float64)
    mask = np.asarray(legal_mask, dtype=bool)
    if pi.ndim != 1 or pi.size == 0:
        raise ValueError("apprentice_pi は 1 次元で 1 つ以上必要です")
    if mask.shape != pi.shape:
        raise ValueError("legal_mask は apprentice_pi と同じ次元である必要があります")
    if not np.all(np.isfinite(pi)) or np.any(pi < 0.0):
        raise ValueError("apprentice_pi は 0 以上の有限な数である必要があります")
    if not mask.any():
        raise ValueError("合法手が 1 つもありません")
    masked = np.where(mask, pi, 0.0)
    total = masked.sum()
    if not math.isfinite(total) or total <= 0.0:
        raise ValueError("合法手上の生徒の確率の合計が 0 のため prior を作れません")
    return masked / total
