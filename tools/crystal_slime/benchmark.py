"""泉のクリスタルスライムの大きさ別の計測（パラメータ数・積和数・CPU の推論遅延）。

設計: doc/ai/CRYSTAL_SLIME_V0.md の「モデル」。GPU の速度と VRAM は含まない（GPU が無い環境。#397）。
積和数は畳み込みと全結合の層の乗算と加算の回数を、1 件の入力について数える。BN と ReLU は数えない。
"""

from __future__ import annotations

import argparse
import json
import statistics
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence

import torch
from torch import nn

from .features import BOARD_SIZE, IN_CHANNELS
from .model import CRYSTAL_SIZES, build_model, param_count

BENCHMARK_SCHEMA = "crystal_size_benchmark_v1"
DEFAULT_WARMUP = 2  # 計測前に捨てる回数（仮の値、#397）
DEFAULT_ITERS = 10  # 遅延の計測回数（仮の値、#397）


# {
#   "責務": {"count_macs": "1 件の入力での畳み込みと全結合の積和数を数える"},
#   "処理": ["畳み込みは 出力の要素数 × 入力チャンネル/グループ × カーネルの面積 を足す", "全結合は 入力数 × 出力数 を足す", "数え終わったらフックを外し、学習の状態を戻す"],
#   "引数": {"model": "対象のモデル"},
#   "戻り値": {"macs": "積和数（整数）"}
# }
def count_macs(model: nn.Module) -> int:
    totals = [0]

    # {"責務": {"hook": "層の出力から積和数を足す"}, "処理": ["畳み込みと全結合の層だけを数える"], "引数": {"module": "層", "inputs": "入力", "output": "出力（1 件分）"}, "戻り値": []}
    def hook(module: nn.Module, inputs: Any, output: torch.Tensor) -> None:
        if isinstance(module, nn.Conv2d):
            kh, kw = module.kernel_size
            per_output = (module.in_channels // module.groups) * kh * kw
            totals[0] += int(output[0].numel()) * per_output
        elif isinstance(module, nn.Linear):
            totals[0] += module.in_features * module.out_features

    handles = [m.register_forward_hook(hook) for m in model.modules() if isinstance(m, (nn.Conv2d, nn.Linear))]
    was_training = model.training
    try:
        model.eval()
        with torch.no_grad():
            model(torch.zeros(1, IN_CHANNELS, BOARD_SIZE, BOARD_SIZE))
    finally:
        for h in handles:
            h.remove()
        model.train(was_training)
    return totals[0]


# {
#   "責務": {"measure_latency": "CPU で 1 件の推論時間を測る"},
#   "処理": ["計測前に warmup 回だけ捨てて実行する", "iters 回の時間（ミリ秒）を測り、中央値と最小値を出す"],
#   "引数": {"model": "対象のモデル", "warmup": "捨てる回数（0 以上）", "iters": "計測の回数（1 以上）"},
#   "戻り値": {"latency": "median_ms・min_ms・iters・batch を持つ辞書"},
#   "エラー": {"ValueError": "warmup が負、または iters が 1 未満のとき"}
# }
def measure_latency(model: nn.Module, warmup: int = DEFAULT_WARMUP, iters: int = DEFAULT_ITERS) -> Dict[str, Any]:
    check_timing(warmup, iters)
    was_training = model.training
    model.eval()
    x = torch.zeros(1, IN_CHANNELS, BOARD_SIZE, BOARD_SIZE)
    times: List[float] = []
    try:
        with torch.no_grad():
            for _ in range(warmup):
                model(x)
            for _ in range(iters):
                t0 = time.perf_counter()
                model(x)
                times.append((time.perf_counter() - t0) * 1000.0)
    finally:
        model.train(was_training)
    return {"median_ms": statistics.median(times), "min_ms": min(times), "iters": iters, "batch": 1}


# {
#   "責務": {"check_timing": "計測の回数を検査する"},
#   "処理": ["warmup が 0 以上か確かめる", "iters が 1 以上か確かめる"],
#   "引数": {"warmup": "捨てる回数", "iters": "計測の回数"},
#   "戻り値": {"ok": "常に true（不正なら例外）"},
#   "エラー": {"ValueError": "範囲外の値のとき"}
# }
def check_timing(warmup: int, iters: int) -> bool:
    if isinstance(warmup, bool) or not isinstance(warmup, int) or warmup < 0:
        raise ValueError("warmup は 0 以上の整数にします")
    if isinstance(iters, bool) or not isinstance(iters, int) or iters < 1:
        raise ValueError("iters は 1 以上の整数にします")
    return True


# {
#   "責務": {"benchmark_size": "名前で指定した大きさの計測記録を作る"},
#   "処理": ["名前が CRYSTAL_SIZES にあるか確かめる", "同じ種で構成を作り、パラメータ数・積和数・CPU の遅延を測る", "記録の形式（schema）を付ける"],
#   "引数": {"model_id": "crystal_s_v1 などの名前", "warmup": "捨てる回数", "iters": "計測の回数"},
#   "戻り値": {"record": "schema・model_id・width・depth・params・macs_per_sample・device・threads・latency を持つ辞書"},
#   "エラー": {"ValueError": "名前が無い、または計測の回数が不正なとき"}
# }
def benchmark_size(model_id: str, warmup: int = DEFAULT_WARMUP, iters: int = DEFAULT_ITERS) -> Dict[str, Any]:
    if model_id not in CRYSTAL_SIZES:
        raise ValueError(f"未知の大きさ: {model_id}")
    check_timing(warmup, iters)
    size = CRYSTAL_SIZES[model_id]
    torch.manual_seed(0)
    model = build_model(size["width"], size["depth"])
    return {
        "schema": BENCHMARK_SCHEMA,
        "model_id": model_id,
        "width": size["width"],
        "depth": size["depth"],
        "params": param_count(model),
        "macs_per_sample": count_macs(model),
        "device": "cpu",
        "threads": torch.get_num_threads(),
        "latency": measure_latency(model, warmup, iters),
    }


# {
#   "責務": {"main": "計測を実行し、JSON を出力またはファイルへ書く"},
#   "処理": ["引数の大きさ（省略時は全て）を計測する", "--out があればそのファイルへ、無ければ標準出力へ JSON を書く"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"status": "0 で成功"},
#   "エラー": {"SystemExit": "引数が不正なとき（argparse）"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="泉のクリスタルスライムの大きさ別の計測（CPU のみ）")
    parser.add_argument("--model-id", action="append", choices=sorted(CRYSTAL_SIZES), help="計測する大きさ（省略時は全て）")
    parser.add_argument("--warmup", type=int, default=DEFAULT_WARMUP)
    parser.add_argument("--iters", type=int, default=DEFAULT_ITERS)
    parser.add_argument("--out", type=Path, help="出力先の JSON ファイル（省略時は標準出力）")
    args = parser.parse_args(argv if argv is not None else sys.argv[1:])
    names = args.model_id or list(CRYSTAL_SIZES)
    records = [benchmark_size(name, args.warmup, args.iters) for name in names]
    text = json.dumps({"schema": BENCHMARK_SCHEMA, "records": records}, ensure_ascii=False, indent=2)
    if args.out:
        args.out.write_text(text + "\n", encoding="utf-8")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
