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


# {
#   "責務": {"mix_prior_with_uniform": "合法手上の prior に一様分布を混ぜ、生徒の方策への固定を和らげる決定的な混合を行う"},
#   "処理": [
#     "prior の次元・非負性・有限性・合計 1 と、legal_mask の次元・合法手の存在を確かめる",
#     "非合法手の prior が 0 であることと、epsilon が 0 以上 1 以下であることを確かめる",
#     "合法手だけに一様分布を作り、(1 - epsilon) * prior + epsilon * 一様分布 を計算する",
#     "非合法手は 0 のままにし、合計 1 を保つ"
#   ],
#   "引数": {
#     "prior": "合法手上の prior 分布（非負、合計 1、非合法手は 0）",
#     "legal_mask": "合法手の位置を True にした配列（prior と同じ次元）",
#     "epsilon": "一様分布の混合比（0 以上 1 以下）。既定 0.25 は AlphaZero 系の根の雑音比に倣う仮の値（#233）"
#   },
#   "戻り値": {"mixed": "混合後の分布（float64、合計 1、非合法手は 0）"},
#   "エラー": {
#     "ValueError": "次元の不一致、prior が負・非有限・合計 1 でない、非合法手に正の値がある、合法手がない、epsilon が範囲外のいずれか"
#   },
#   "補足": [
#     "退けた案: epsilon = 0（生徒の方策に固定され、探索の多様性が失われる）、epsilon が 0.5 以上（教師としての生徒の影響が強すぎる）",
#     "v1 は Dirichlet ノイズを使わず、決定的な混合のみを行う（乱数を入れると再現性の検査が難しくなるため）",
#     "混合比は学習の検証で調整する対象であり、この既定値を最終値とは扱わない（#233）"
#   ]
# }
def mix_prior_with_uniform(prior: Sequence[float], legal_mask: Sequence[bool], epsilon: float = 0.25) -> np.ndarray:
    p = np.asarray(prior, dtype=np.float64)
    mask = np.asarray(legal_mask, dtype=bool)
    if p.ndim != 1 or p.size == 0:
        raise ValueError("prior は 1 次元で 1 つ以上必要です")
    if mask.shape != p.shape:
        raise ValueError("legal_mask は prior と同じ次元である必要があります")
    if not np.all(np.isfinite(p)) or np.any(p < 0.0):
        raise ValueError("prior は 0 以上の有限な数である必要があります")
    if not math.isclose(float(p.sum()), 1.0, abs_tol=1e-6):
        raise ValueError("prior は合計 1 である必要があります")
    if np.any(p[~mask] != 0.0):
        raise ValueError("非合法手の prior は 0 である必要があります")
    if not mask.any():
        raise ValueError("合法手が 1 つもありません")
    if not (math.isfinite(epsilon) and 0.0 <= epsilon <= 1.0):
        raise ValueError("epsilon は 0 以上 1 以下である必要があります")
    uniform = mask.astype(np.float64) / float(mask.sum())
    return (1.0 - epsilon) * p + epsilon * uniform
