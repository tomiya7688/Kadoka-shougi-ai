"""山の上のプロペラスライム（Issue #399）の batch-1 推論時間の計測と統計の純粋関数。

計測値の平均・中央値・p95 と、評価回数の換算（eval/s）を提供する。
計測は時計関数と同期関数を注入できるので、試験では偽の時計で決まる値を確かめられる。
GPU の計測（GTX1080 など）は実機で行う。ここでは実機がなくても動く部品だけを置く。
"""

from __future__ import annotations

import math
import time
from typing import Any, Callable, Dict, List, Optional, Sequence

import torch
from torch import nn


# {
#   "責務": {"latency_stats": "batch-1 推論時間の標本から平均・中央値・p95・eval/s を求める（Issue #399）"},
#   "処理": ["標本が空なら例外", "平均・中央値を求める", "p95 は最近傍順位法（ceil(0.95*n) 番目）で求める", "平均から eval/s を求める"],
#   "引数": {"samples_ms": "1 回ずつの推論時間（ms）の列"},
#   "戻り値": {"stats": "mean_ms / median_ms / p95_ms / eval_per_s の辞書"},
#   "エラー": {"ValueError": "標本が空、または負の時間を含む"},
#   "補足": ["eval_per_s は平均時間の逆数（1000 / mean_ms）。平均が 0 のときは None"]
# }
def latency_stats(samples_ms: Sequence[float]) -> Dict[str, Optional[float]]:
    if not samples_ms:
        raise ValueError("推論時間の標本が空です")
    if any(s < 0 for s in samples_ms):
        raise ValueError("負の推論時間は扱えません")
    ordered = sorted(float(s) for s in samples_ms)
    n = len(ordered)
    mean = sum(ordered) / n
    if n % 2 == 1:
        median = ordered[n // 2]
    else:
        median = (ordered[n // 2 - 1] + ordered[n // 2]) / 2
    # 最近傍順位法。例えば 20 個なら 19 番目（index 18）
    rank = math.ceil(0.95 * n)
    p95 = ordered[rank - 1]
    eval_per_s = None if mean <= 0 else 1000.0 / mean
    return {
        "mean_ms": mean,
        "median_ms": median,
        "p95_ms": p95,
        "eval_per_s": eval_per_s,
    }


# {
#   "責務": {"measure_batch1_latency": "モデルの batch-1 推論時間（ms）を繰り返し計測する（Issue #399）"},
#   "処理": ["モデルを eval にし、モデルと同じ device に入力 1 サンプルのゼロ入力を作る", "warmup 回は時間を記録せずに流す", "repeat 回を同期関数と時計で挟んで計測する", "モデルの学習状態を戻す"],
#   "引数": {"model": "forward(x) を持つ nn.Module", "in_features": "1 サンプルの平坦な入力の長さ C*H*W", "warmup": "記録しない試行回数（0 以上）", "repeat": "記録する試行回数（1 以上）", "clock": "秒を返す時計関数（既定は time.perf_counter）", "sync": "計測前後に呼ぶ同期関数（CUDA なら torch.cuda.synchronize）。None なら何もしない"},
#   "戻り値": {"samples_ms": "repeat 回の推論時間（ms）の列"},
#   "エラー": {"ValueError": "warmup が負、または repeat が 1 未満"},
#   "補足": ["実機の値は GPU 上で実行して得る。CPU では同じ関数で動くが、GTX1080 の結果とは別物"]
# }
def measure_batch1_latency(
    model: nn.Module,
    in_features: int,
    warmup: int,
    repeat: int,
    clock: Callable[[], float] = time.perf_counter,
    sync: Optional[Callable[[], Any]] = None,
) -> List[float]:
    if warmup < 0:
        raise ValueError("warmup は 0 以上にしてください")
    if repeat < 1:
        raise ValueError("repeat は 1 以上にしてください")

    def _sync() -> None:
        # {"責務": {"_sync": "同期関数があれば呼ぶ"}, "処理": ["sync が None でなければ呼ぶ"], "引数": {}, "戻り値": []}
        if sync is not None:
            sync()

    was_training = model.training
    model.eval()
    samples: List[float] = []
    try:
        first = next(model.parameters(), None)
        x = torch.zeros(1, in_features, device=None if first is None else first.device)
        with torch.no_grad():
            for _ in range(warmup):
                model(x)
            for _ in range(repeat):
                _sync()
                start = clock()
                model(x)
                _sync()
                end = clock()
                samples.append((end - start) * 1000.0)
    finally:
        model.train(was_training)
    return samples
