#!/usr/bin/env python3
"""分布 Value の推論カーネル（native/dist_value_kernel.cpp。AVX2+FMA の明示的な SIMD 版）を ctypes で呼ぶ（#308、D-54）。

共有ライブラリは環境変数 KADOKA_HIRUMAE_KERNEL のパス、または候補のビルド先から探す。
見つからなければ None を返し、呼び出し側は numpy の実装へ戻る。
"""

from __future__ import annotations

import ctypes
import os
from pathlib import Path
from typing import Optional

import numpy as np

ENV_NAME = "KADOKA_HIRUMAE_KERNEL"
_LIB_NAMES = ("libkadoka_hirumae_kernel.so", "libkadoka_hirumae_kernel.dylib", "kadoka_hirumae_kernel.dll")
_cache: dict[str, Optional[ctypes.CDLL]] = {}


# {
#   "責務": {"load_kernel": "共有ライブラリを読み込み、関数の型を設定して返す"},
#   "処理": ["環境変数のパス（ファイルまたはディレクトリ）を調べる", "読めなければ None を返す", "結果を覚える"],
#   "戻り値": {"lib": "ctypes のライブラリ。見つからなければ None"}
# }
def load_kernel() -> Optional[ctypes.CDLL]:
    spec = os.environ.get(ENV_NAME, "")
    if spec in _cache:
        return _cache[spec]
    lib: Optional[ctypes.CDLL] = None
    candidates: list[Path] = []
    if spec:
        path = Path(spec)
        candidates = [path] if path.is_file() else [path / name for name in _LIB_NAMES]
    for candidate in candidates:
        if candidate.is_file():
            try:
                lib = ctypes.CDLL(str(candidate))
            except OSError:
                lib = None
            break
    if lib is not None:
        pointer = ctypes.POINTER(ctypes.c_double)
        args = [ctypes.c_int, ctypes.c_int, ctypes.c_int, pointer, pointer, pointer, pointer, pointer, pointer]
        lib.hirumae_predict_probs.argtypes = args
        lib.hirumae_predict_probs.restype = ctypes.c_int
        lib.hirumae_predict_probs_scalar.argtypes = args
        lib.hirumae_predict_probs_scalar.restype = None
        if hasattr(lib, "hirumae_predict_probs_avx2"):
            lib.hirumae_predict_probs_avx2.argtypes = args
            lib.hirumae_predict_probs_avx2.restype = None
        lib.hirumae_kernel_has_avx2.restype = ctypes.c_int
    _cache[spec] = lib
    return lib


# {
#   "責務": {"predict_probs_native": "カーネルでカテゴリ分布の確率を求める"},
#   "引数": {"lib": "load_kernel の結果", "x": "特徴量（n×dim）", "mean": "平均", "scale": "標準偏差", "w": "重み（クラス×dim）", "b": "バイアス", "variant": "dispatch・scalar・avx2"},
#   "戻り値": {"probs": "n×クラスの確率"},
#   "エラー": {"ValueError": "形が合わない・変種が使えない時に送出される"}
# }
def predict_probs_native(lib: ctypes.CDLL, x: np.ndarray, mean: np.ndarray, scale: np.ndarray, w: np.ndarray, b: np.ndarray, variant: str = "dispatch") -> np.ndarray:
    x = np.ascontiguousarray(x, dtype=np.float64)
    mean, scale = np.ascontiguousarray(mean, dtype=np.float64), np.ascontiguousarray(scale, dtype=np.float64)
    w, b = np.ascontiguousarray(w, dtype=np.float64), np.ascontiguousarray(b, dtype=np.float64)
    n, dim = x.shape
    classes = w.shape[0]
    if w.shape[1] != dim or mean.shape != (dim,) or scale.shape != (dim,) or b.shape != (classes,):
        raise ValueError("形が合いません")
    out = np.empty((n, classes), dtype=np.float64)
    ptr = lambda a: a.ctypes.data_as(ctypes.POINTER(ctypes.c_double))  # noqa: E731
    call = (n, dim, classes, ptr(x), ptr(mean), ptr(scale), ptr(w), ptr(b), ptr(out))
    if variant == "dispatch":
        if lib.hirumae_predict_probs(*call) != 0:
            raise ValueError("カーネルが引数を拒否しました")
    elif variant == "scalar":
        lib.hirumae_predict_probs_scalar(*call)
    elif variant == "avx2":
        if not hasattr(lib, "hirumae_predict_probs_avx2") or not lib.hirumae_kernel_has_avx2():
            raise ValueError("AVX2 版は使えません")
        lib.hirumae_predict_probs_avx2(*call)
    else:
        raise ValueError(f"未知の変種です: {variant}")
    return out
