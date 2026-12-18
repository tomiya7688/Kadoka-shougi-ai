"""SIMD カーネル（tools/privileged_distill/native/yuna_simd.cpp）の Python 側の呼び出し（Issue #316、D-54）。

環境変数 KADOKA_YUNA_SIMD_LIB に共有ライブラリのパスがあれば ctypes で読み込み、AVX2 のカーネルを使います。
無い時は numpy で同じ計算をし、backend() で実際に使われた実装名を返します。
"""

from __future__ import annotations

import ctypes
import os
from typing import Optional, Sequence

import numpy as np

_LIB: Optional[ctypes.CDLL] = None
_LOADED = False


# {
#   "責務": {"_load": "環境変数で指定された SIMD ライブラリを一度だけ読み込む"},
#   "処理": ["環境変数が無ければ None", "あれば CDLL で開き、引数の型を設定する"],
#   "引数": {},
#   "戻り値": {"lib": "読み込んだライブラリ、無ければ None"},
#   "エラー": {"OSError": "パスが指定されたが読み込めない"}
# }
def _load() -> Optional[ctypes.CDLL]:
    global _LIB, _LOADED
    if _LOADED:
        return _LIB
    _LOADED = True
    path = os.environ.get("KADOKA_YUNA_SIMD_LIB", "")
    if not path:
        return None
    lib = ctypes.CDLL(path)
    lib.yuna_backend.restype = ctypes.c_char_p
    p = ctypes.c_void_p
    i64 = ctypes.c_int64
    lib.yuna_dot_rows.argtypes = [p, p, i64, i64, p]
    lib.yuna_dot_rows.restype = ctypes.c_int
    lib.yuna_mix_rows.argtypes = [p, p, i64, i64, i64, p]
    lib.yuna_mix_rows.restype = ctypes.c_int
    _LIB = lib
    return lib


# {
#   "責務": {"backend": "実際に使われる計算の実装名を返す"},
#   "処理": ["ライブラリがあれば yuna_backend の結果、無ければ numpy を返す"],
#   "引数": {},
#   "戻り値": {"name": "avx2・scalar・numpy のいずれか"}
# }
def backend() -> str:
    lib = _load()
    if lib is None:
        return "numpy"
    return lib.yuna_backend().decode("ascii")


# {
#   "責務": {"dot_rows": "行ごとの内積を計算する（SIMD があれば SIMD）"},
#   "処理": ["float32 の連続配列にして、ライブラリか numpy で計算する"],
#   "引数": {"p": "n×d の行列", "q": "n×d の行列"},
#   "戻り値": {"out": "長さ n の float32 配列"},
#   "エラー": {"ValueError": "形が一致しない"}
# }
def dot_rows(p: np.ndarray, q: np.ndarray) -> np.ndarray:
    if p.shape != q.shape or p.ndim != 2:
        raise ValueError("p と q は同じ形の 2 次元配列です")
    pa = np.ascontiguousarray(p, dtype=np.float32)
    qa = np.ascontiguousarray(q, dtype=np.float32)
    n, d = pa.shape
    out = np.zeros(n, dtype=np.float32)
    lib = _load()
    if lib is None:
        out[:] = np.einsum("ij,ij->i", pa.astype(np.float64), qa.astype(np.float64))
        return out
    status = lib.yuna_dot_rows(pa.ctypes.data, qa.ctypes.data, n, d, out.ctypes.data)
    if status != 0:
        raise ValueError("SIMD カーネルが引数を拒否しました")
    return out


# {
#   "責務": {"mix_policies": "K 個の方策行列を重み付きで混ぜる（正規化した重み）"},
#   "処理": ["重みを非負で和が正か確かめ、ライブラリか numpy で加重平均する"],
#   "引数": {"weights": "長さ K の重み", "policies": "K 個の (n, d) 配列"},
#   "戻り値": {"out": "(n, d) の float32 配列"},
#   "エラー": {"ValueError": "重みが不正、または形が揃わない"}
# }
def mix_policies(weights: Sequence[float], policies: Sequence[np.ndarray]) -> np.ndarray:
    w = np.asarray(weights, dtype=np.float32)
    if w.ndim != 1 or w.size != len(policies) or np.any(w < 0) or w.sum() <= 0:
        raise ValueError("重みは非負で、候補数と一致し、和が正です")
    stack = np.ascontiguousarray(np.stack([np.asarray(p, dtype=np.float32) for p in policies]))
    k, n, d = stack.shape
    out = np.zeros((n, d), dtype=np.float32)
    lib = _load()
    if lib is None:
        out[:] = np.tensordot(w / w.sum(), stack.astype(np.float64), axes=1)
        return out
    status = lib.yuna_mix_rows(w.ctypes.data, stack.ctypes.data, k, n, d, out.ctypes.data)
    if status != 0:
        raise ValueError("SIMD カーネルが引数を拒否しました")
    return out


__all__ = ["backend", "dot_rows", "mix_policies"]
