"""Board-GhostNet の PyTorch 版を batch 1 で測る（Issue #401）。GTX1080 は `--device cuda` で実行する。"""

from __future__ import annotations

import argparse
import json
import statistics
import sys
import time
from pathlib import Path
from typing import Any, Optional, Sequence

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import torch  # noqa: E402

from learning_core.ghostnet import BoardGhostNet, GhostNetConfig  # noqa: E402

# 規模ごとの (幅, 段数, SE の縮約)。C++ の yuyuru_config と同じ仮の値 #401
SCALES = {"xs": (16, 2, 0), "s": (24, 3, 0), "m": (32, 4, 4), "l": (40, 5, 4)}


# {
#   "責務": {"measure": "batch 1 の推論を繰り返して遅延と VRAM を測る"},
#   "処理": ["warmup する", "GPU は同期してから時刻を取る", "中央値と p95 と VRAM の最大値を返す"],
#   "引数": {"scale": "規模名", "ratio": "ghost ratio", "kernel": "cheap の一辺", "device": "torch.device", "runs": "回数"},
#   "戻り値": {"entry": "測定値の辞書"}
# }
def measure(scale: str, ratio: int, kernel: int, device: Any, runs: int) -> dict:
    width, blocks, se = SCALES[scale]
    config = GhostNetConfig(width=width, expand_channels=width * 2, blocks=blocks, se_reduction=se, ratio=ratio, cheap_kernel=kernel)
    model = BoardGhostNet(config).to(device).eval()
    x = torch.zeros(1, config.input_channels, 9, 9, device=device)
    cuda = device.type == "cuda"
    if cuda:
        torch.cuda.reset_peak_memory_stats(device)
    samples = []
    with torch.inference_mode():
        for i in range(-max(1, runs // 10), runs):
            start = time.perf_counter()
            model(x)
            if cuda:
                torch.cuda.synchronize(device)
            if i >= 0:
                samples.append((time.perf_counter() - start) * 1000.0)
    samples.sort()
    median = statistics.median(samples)
    return {
        "name": f"yuyuru-{scale}-v1-r{ratio}-k{kernel}",
        "params": sum(p.numel() for p in model.parameters()),
        "latency_ms": median,
        "p95_ms": samples[len(samples) * 95 // 100],
        "eval_per_s": 1000.0 / median,
        "vram_bytes": torch.cuda.max_memory_allocated(device) if cuda else None,
    }


# {
#   "責務": {"main": "規模・ratio・cheap の組を測って JSON を出す"},
#   "処理": ["引数を読む", "cuda 指定で GPU が無ければ失敗する", "全組を測る"],
#   "引数": {"argv": "--device, --runs, --scales"},
#   "戻り値": {"code": "0 は成功、2 は GPU なし"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    parser.add_argument("--runs", type=int, default=100)  # 仮の値 #401
    parser.add_argument("--scales", nargs="+", choices=tuple(SCALES), default=list(SCALES))
    args = parser.parse_args(argv)
    if args.device == "cuda" and not torch.cuda.is_available():
        print("GPU がありません。GTX1080 の測定は実機で実行してください。", file=sys.stderr)
        return 2
    if args.device == "cpu":
        torch.set_num_threads(1)
    device = torch.device(args.device)
    name = torch.cuda.get_device_name(device) if args.device == "cuda" else "cpu"
    entries = [measure(s, r, k, device, args.runs) for s in args.scales for r in (1, 2, 3, 4) for k in (3, 5)]
    print(json.dumps({"family": "yuyuru", "device": name, "runs": args.runs, "entries": entries}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
