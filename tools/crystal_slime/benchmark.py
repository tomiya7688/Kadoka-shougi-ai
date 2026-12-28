"""モデルサイズごとの規模・遅延・VRAM の計測（scaling / GTX1080 benchmark、#397）。

実行: PYTHONPATH=tools python3 -m crystal_slime.benchmark --device cuda --out bench.json
GTX1080 の実測は、その GPU を持つ環境でこの命令を実行する（CPU の値で代用しない、#397）。
"""

from __future__ import annotations

import argparse
import json
import time
from pathlib import Path
from typing import Any, Dict, Optional, Sequence

import torch

from .features import BOARD_SIZE, IN_CHANNELS
from .model import CRYSTAL_SIZES, build_model, mac_count, param_count

SCHEMA = "crystal_benchmark_v1"


# {
#   "責務": {"measure_model": "1 つの構成の規模と推論の遅延を測る"},
#   "処理": [
#     "パラメータ数と MAC を数える",
#     "1 回の暖機の後、repeats 回の順伝播の平均時間を測る（CUDA は同期してから計時する）",
#     "CUDA なら順伝播中の最大確保量を VRAM にする（CPU では None）"
#   ],
#   "引数": {"width": "チャンネル数", "depth": "ブロック数", "device": "cpu か cuda", "batch": "バッチ", "repeats": "計測の回数"},
#   "戻り値": {"row": "規模・遅延（ms）・毎秒局面数・VRAM の辞書"}
# }
def measure_model(width: int, depth: int, device: str = "cpu", batch: int = 1, repeats: int = 10) -> Dict[str, Any]:
    cuda = device.startswith("cuda")
    model = build_model(width, depth).to(device).eval()
    params, macs = param_count(model), mac_count(model)
    x = torch.zeros(batch, IN_CHANNELS, BOARD_SIZE, BOARD_SIZE, device=device)
    with torch.no_grad():
        model(x)
        if cuda:
            torch.cuda.synchronize(device)
            torch.cuda.reset_peak_memory_stats(device)
        start = time.perf_counter()
        for _ in range(repeats):
            model(x)
        if cuda:
            torch.cuda.synchronize(device)
        elapsed = (time.perf_counter() - start) / repeats
    return {
        "width": width,
        "depth": depth,
        "params": params,
        "macs": macs,
        "batch": batch,
        "latency_ms": elapsed * 1000.0,
        "positions_per_second": batch / elapsed,
        "vram_bytes": torch.cuda.max_memory_allocated(device) if cuda else None,
    }


# {
#   "責務": {"scaling_report": "Crystal-S/M/L の計測と、外から与える Rating を 1 つの記録にする"},
#   "処理": ["装置名を記録し、各構成を測る", "Rating が無い構成は None にする（推定しない）"],
#   "引数": {"device": "cpu か cuda", "ratings": "名前から Rating への辞書", "batch": "バッチ", "repeats": "計測の回数"},
#   "戻り値": {"report": "schema・device・device_name・models を持つ辞書"}
# }
def scaling_report(
    device: str = "cpu", ratings: Optional[Dict[str, float]] = None, batch: int = 1, repeats: int = 10
) -> Dict[str, Any]:
    name = torch.cuda.get_device_name(device) if device.startswith("cuda") else "cpu"
    models = []
    for model_id, size in CRYSTAL_SIZES.items():
        row = measure_model(size["width"], size["depth"], device, batch, repeats)
        row.update(model_id=model_id, rating=(ratings or {}).get(model_id))
        models.append(row)
    return {"schema": SCHEMA, "device": device, "device_name": name, "models": models}


# {
#   "責務": {"main": "計測を実行して JSON に書く"},
#   "処理": ["CUDA 指定で CUDA が無ければ終了コード 2 にする（CPU に切り替えない）", "scaling_report を書く"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "終了コード"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Crystal の計測")
    parser.add_argument("--device", default="cpu")
    parser.add_argument("--batch", type=int, default=1)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args(argv)
    if args.device.startswith("cuda") and not torch.cuda.is_available():
        print("CUDA が使えないため計測しません")
        return 2
    report = scaling_report(args.device, batch=args.batch)
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
