"""ヒトモドキの推論の明示 SIMD 経路と、自己対局用の局面ツールの呼び出し（Issue #315、D-54）。

- SimdStep: CausalSequencePV の step を、重みを numpy に写して計算する。行列ベクトル積と注意は AVX2 のカーネル（C++）を使う。
- PositionTool: kadoka_hitomodoki_position を常駐させ、合法手・終局・盤面を得る。
ライブラリの場所は環境変数 KADOKA_HITOMODOKI_SIMD と KADOKA_HITOMODOKI_POSITION で指定する（CMake の ctest が設定する）。
"""

from __future__ import annotations

import ctypes
import math
import os
import subprocess
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

import numpy as np

SIMD_ENV = "KADOKA_HITOMODOKI_SIMD"
POSITION_ENV = "KADOKA_HITOMODOKI_POSITION"
_ERF = np.frompyfunc(math.erf, 1, 1)


# {
#   "責務": {"load_simd": "AVX2 カーネルの共有ライブラリを読み込む"},
#   "処理": ["環境変数の場所を読む", "ctypes で関数の型を決める"],
#   "引数": {"path": "共有ライブラリの場所。None なら環境変数 KADOKA_HITOMODOKI_SIMD"},
#   "戻り値": {"lib": "ctypes のライブラリ"},
#   "エラー": {"RuntimeError": "場所が無い、または読み込めない"}
# }
def load_simd(path: Optional[str] = None) -> Any:
    location = path or os.environ.get(SIMD_ENV)
    if not location:
        raise RuntimeError(f"AVX2 カーネルの場所が未指定です（環境変数 {SIMD_ENV}）")
    try:
        lib = ctypes.CDLL(location)
    except OSError as error:
        raise RuntimeError(f"AVX2 カーネルを読み込めません: {location}") from error
    f32p = np.ctypeslib.ndpointer(dtype=np.float32, flags="C_CONTIGUOUS")
    lib.hm_has_avx2.restype = ctypes.c_int
    lib.hm_gemv.argtypes = [f32p, f32p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, f32p]
    lib.hm_gemv.restype = None
    lib.hm_attention.argtypes = [f32p, f32p, f32p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_float, f32p, f32p]
    lib.hm_attention.restype = None
    return lib


# {
#   "責務": {"gemv": "y = W x + b を AVX2 のカーネルで計算する"},
#   "処理": ["W を行優先の float32 にする", "b が None なら NULL を渡す", "出力の配列を作って返す"],
#   "引数": {"lib": "load_simd の結果", "w": "(rows, cols) の重み", "x": "(cols,) の入力", "b": "(rows,) のバイアス、または None"},
#   "戻り値": {"y": "(rows,) の出力"}
# }
def gemv(lib: Any, w: np.ndarray, x: np.ndarray, b: Optional[np.ndarray]) -> np.ndarray:
    rows, cols = w.shape
    out = np.empty(rows, dtype=np.float32)
    bias = None if b is None else np.ascontiguousarray(b, dtype=np.float32)
    lib.hm_gemv(np.ascontiguousarray(w, dtype=np.float32), np.ascontiguousarray(x, dtype=np.float32),
                None if bias is None else bias.ctypes.data_as(ctypes.c_void_p), rows, cols, out)
    return out


# {
#   "責務": {"attention": "問い 1 つに対する注意を AVX2 のカーネルで計算する"},
#   "処理": ["ヘッドごとの問い・鍵・値を連続した配列にする", "カーネルで softmax と重み付き和を計算する"],
#   "引数": {"lib": "load_simd の結果", "q": "(heads, dh)", "k": "(heads, len, dh)", "v": "(heads, len, dh)", "scale": "1/sqrt(dh)"},
#   "戻り値": {"out": "(heads, dh)"}
# }
def attention(lib: Any, q: np.ndarray, k: np.ndarray, v: np.ndarray, scale: float) -> np.ndarray:
    heads, dh = q.shape
    length = k.shape[1]
    out = np.empty((heads, dh), dtype=np.float32)
    scratch = np.empty(length, dtype=np.float32)
    lib.hm_attention(np.ascontiguousarray(q, dtype=np.float32), np.ascontiguousarray(k, dtype=np.float32),
                     np.ascontiguousarray(v, dtype=np.float32), heads, length, dh, float(scale), out, scratch)
    return out


# {
#   "責務": {"layer_norm": "最後の軸で正規化する（torch.nn.LayerNorm と同じ式、eps 1e-5）"},
#   "処理": ["平均と分散を取る", "正規化してから重みとバイアスをかける"],
#   "引数": {"x": "(W,) の入力", "weight": "(W,)", "bias": "(W,)"},
#   "戻り値": {"y": "(W,) の出力"}
# }
def layer_norm(x: np.ndarray, weight: np.ndarray, bias: np.ndarray) -> np.ndarray:
    mean = x.mean()
    var = ((x - mean) ** 2).mean()
    return ((x - mean) / np.sqrt(var + 1e-5) * weight + bias).astype(np.float32)


# {
#   "責務": {"gelu": "厳密な GELU（torch.nn.GELU の既定と同じ）を返す"},
#   "処理": ["erf を使って 0.5x(1+erf(x/√2)) を計算する"],
#   "引数": {"x": "入力"},
#   "戻り値": {"y": "同じ形の出力"}
# }
def gelu(x: np.ndarray) -> np.ndarray:
    return (0.5 * x * (1.0 + _ERF(x / math.sqrt(2.0)).astype(np.float32))).astype(np.float32)


# {
#   "責務": {"SimdStep": "CausalSequencePV の 1 手ぶんの step を numpy と AVX2 カーネルで計算する"},
#   "フィールド": {"lib": "AVX2 カーネル", "w": "重みの辞書（numpy）", "spec": "SequenceSpec の辞書", "heads": "注意ヘッド数", "depth": "層数"}
# }
class SimdStep:
    # {"責務": {"__init__": "モデルの重みを numpy に写す"}, "処理": ["state_dict を float32 の numpy にする", "大きさを控える"], "引数": {"model": "CausalSequencePV", "lib": "load_simd の結果"}, "戻り値": []}
    def __init__(self, model: Any, lib: Any) -> None:
        self.lib = lib
        self.w = {k: v.detach().cpu().numpy().astype(np.float32) for k, v in model.state_dict().items()}
        self.heads = model.spec.heads
        self.depth = model.spec.depth
        self.width = model.spec.width
        self.max_len = model.spec.max_len
        self.dh = self.width // self.heads

    # {
    #   "責務": {"step": "1 手追加した位置の方策と価値を返す（KV キャッシュ付き）"},
    #   "処理": ["トークンと特徴を埋め込み、位置を足す", "各層で正規化、QKV、注意（AVX2）、射影、MLP を計算する", "最後に方策（AVX2 の gemv）と価値を出す"],
    #   "引数": {"move_id": "着手 ID", "extra": "(extra_dim,) の特徴", "cache": "前回の状態。None は最初", "window": "見てよい直近の手数。None は全履歴"},
    #   "戻り値": {"logits": "(policy_dim,)", "value": "価値", "cache": "次に渡す状態"},
    #   "エラー": {"ValueError": "位置が max_len を超える"}
    # }
    def step(self, move_id: int, extra: np.ndarray, cache: Optional[dict], window: Optional[int]) -> Tuple[np.ndarray, float, dict]:
        pos = 0 if cache is None else cache["pos"]
        if pos >= self.max_len:
            raise ValueError(f"位置 {pos} が max_len {self.max_len} を超えています")
        w = self.w
        h = w["tok.weight"][move_id] + gemv(self.lib, w["extra.weight"], extra, w["extra.bias"]) + w["pos.weight"][pos]
        layers = [None] * self.depth if cache is None else cache["layers"]
        new_layers = []
        for i in range(self.depth):
            p = f"blocks.{i}."
            x = layer_norm(h, w[p + "ln1.weight"], w[p + "ln1.bias"])
            qkv = gemv(self.lib, w[p + "qkv.weight"], x, w[p + "qkv.bias"])
            q = qkv[: self.width].reshape(self.heads, self.dh)
            k_new = qkv[self.width: 2 * self.width].reshape(self.heads, 1, self.dh)
            v_new = qkv[2 * self.width:].reshape(self.heads, 1, self.dh)
            if layers[i] is None:
                k, v = k_new, v_new
            else:
                k = np.concatenate([layers[i][0], k_new], axis=1)
                v = np.concatenate([layers[i][1], v_new], axis=1)
            if window is not None:
                k = k[:, -window:]
                v = v[:, -window:]
            new_layers.append((np.ascontiguousarray(k), np.ascontiguousarray(v)))
            att = attention(self.lib, q, k, v, 1.0 / math.sqrt(self.dh)).reshape(self.width)
            h = h + gemv(self.lib, w[p + "proj.weight"], att, w[p + "proj.bias"])
            x2 = layer_norm(h, w[p + "ln2.weight"], w[p + "ln2.bias"])
            m = gelu(gemv(self.lib, w[p + "mlp.0.weight"], x2, w["blocks." + str(i) + ".mlp.0.bias"]))
            h = h + gemv(self.lib, w[p + "mlp.2.weight"], m, w[p + "mlp.2.bias"])
        hn = layer_norm(h, w["norm.weight"], w["norm.bias"])
        logits = gemv(self.lib, w["policy.weight"], hn, w["policy.bias"])
        v1 = np.maximum(gemv(self.lib, w["value.0.weight"], hn, w["value.0.bias"]), 0.0)
        value = float(np.tanh(gemv(self.lib, w["value.2.weight"], v1, w["value.2.bias"])[0]))
        return logits, value, {"pos": pos + 1, "layers": new_layers}


# {
#   "責務": {"PositionTool": "kadoka_hitomodoki_position を常駐させ、合法手・終局・盤面を問い合わせる"},
#   "フィールド": {"proc": "子プロセス"}
# }
class PositionTool:
    # {"責務": {"__init__": "ツールを起動する"}, "処理": ["環境変数または引数の場所で子プロセスを起動する"], "引数": {"path": "ツールの場所。None なら環境変数 KADOKA_HITOMODOKI_POSITION"}, "戻り値": [], "エラー": {"RuntimeError": "場所が無い"}}
    def __init__(self, path: Optional[str] = None) -> None:
        location = path or os.environ.get(POSITION_ENV)
        if not location or not Path(location).exists():
            raise RuntimeError(f"局面ツールの場所が不正です（環境変数 {POSITION_ENV}）")
        self.proc = subprocess.Popen([location], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    # {
    #   "責務": {"send": "コマンドを 1 行送り、JSON の応答を読む"},
    #   "処理": ["行を書いて読む", "error があれば例外にする"],
    #   "引数": {"command": "reset・move・query のいずれか"},
    #   "戻り値": {"info": "局面の辞書"},
    #   "エラー": {"RuntimeError": "ツールが応答しない、またはエラーを返した"}
    # }
    def send(self, command: str) -> Dict[str, Any]:
        import json

        self.proc.stdin.write(command + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError("局面ツールが応答しません")
        info = json.loads(line)
        if "error" in info:
            raise RuntimeError(info["error"])
        return info

    # {
    #   "責務": {"close": "子プロセスを終わらせる"},
    #   "処理": ["標準入力を閉じて待つ"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def close(self) -> None:
        self.proc.stdin.close()
        self.proc.stdout.close()
        self.proc.wait(timeout=10)


# {
#   "責務": {"board_codes_of": "局面の辞書から盤の符号（95 個）を取り出す"},
#   "処理": ["盤 81 マスと先後の持ち駒を並べる"],
#   "引数": {"info": "PositionTool の応答"},
#   "戻り値": {"codes": "95 個の整数の列"}
# }
def board_codes_of(info: Dict[str, Any]) -> List[int]:
    return list(info["board"]) + list(info["hands"])


# {
#   "責務": {"benchmark_gemv": "方策の行列ベクトル積（MOVE_VOCAB×width）を torch と AVX2 で比べる"},
#   "処理": ["同じ重みと入力で、torch の linear と AVX2 の gemv を repeat 回ずつ動かす", "中央値（ミリ秒）を返す"],
#   "引数": {"lib": "load_simd の結果", "rows": "出力次元", "cols": "入力次元", "repeat": "繰り返し回数"},
#   "戻り値": {"torch_ms": "torch の中央値（ms）", "simd_ms": "AVX2 の中央値（ms）", "max_abs_diff": "両者の最大差"}
# }
def benchmark_gemv(lib: Any, rows: int, cols: int, repeat: int = 20) -> Dict[str, float]:
    import statistics
    import time

    import torch

    rng = np.random.default_rng(0)
    w = rng.standard_normal((rows, cols)).astype(np.float32)
    x = rng.standard_normal(cols).astype(np.float32)
    wt = torch.from_numpy(w)
    xt = torch.from_numpy(x)
    torch_times, simd_times = [], []
    for _ in range(repeat):
        start = time.perf_counter()
        ref = torch.nn.functional.linear(xt, wt).numpy()
        torch_times.append((time.perf_counter() - start) * 1000.0)
        start = time.perf_counter()
        got = gemv(lib, w, x, None)
        simd_times.append((time.perf_counter() - start) * 1000.0)
    return {
        "torch_ms": statistics.median(torch_times),
        "simd_ms": statistics.median(simd_times),
        "max_abs_diff": float(np.max(np.abs(ref - got))),
    }

