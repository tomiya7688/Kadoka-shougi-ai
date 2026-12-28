"""山の上のプロペラスライム（Issue #399）の MBConv / Fused-MBConv と GPU の計測 CLI。

使い方（GTX1080 の実機）:
    python3 -m learning_core.propeller_benchmark --device cuda --output report.json
（tools ディレクトリで実行する。出力は ui/propeller_dashboard で読める）
"""

from __future__ import annotations

import argparse
import itertools
import json
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence

import torch

from .models import MBCONV_BLOCKS, PROPELLER_PRESETS, ModelSpec, build_model, propeller_spec
from .propeller_efficiency import count_macs, count_parameters, efficiency_ratios, pareto_frontier
from .propeller_latency import latency_stats, measure_batch1_latency
from .propeller_modes import ACTION_DIM, feature_shape

# 比較する拡張率・カーネル・SE の縮小率（Issue #399 の比較の候補）。
EXPANSION_CONFIGS = (2, 4, 6)
KERNEL_CONFIGS = (3, 5, 7)
SE_CONFIGS = (0.0, 0.25)
REPORT_SCHEMA = "kadoka.propeller_benchmark.v1"


# {
#   "責務": {"sweep_specs": "大きさ・ブロック・拡張率・カーネル・SE の組の ModelSpec を作る"},
#   "処理": ["指定の候補の直積を propeller_spec に渡す"],
#   "引数": {"sizes": "大きさ", "blocks": "ブロック種類", "expansions": "拡張率", "kernels": "カーネル", "se_ratios": "SE の縮小率"},
#   "戻り値": {"specs": "(大きさ, ModelSpec) の列"}
# }
def sweep_specs(
    sizes: Sequence[str] = ("S", "M", "L"),
    blocks: Sequence[str] = MBCONV_BLOCKS,
    expansions: Sequence[int] = EXPANSION_CONFIGS,
    kernels: Sequence[int] = KERNEL_CONFIGS,
    se_ratios: Sequence[float] = SE_CONFIGS,
) -> List[tuple]:
    return [
        (size, propeller_spec(size, feature_shape(), ACTION_DIM, expansion, kernel, se, block))
        for size, block, expansion, kernel, se in itertools.product(sizes, blocks, expansions, kernels, se_ratios)
    ]


# {
#   "責務": {"benchmark_spec": "1 構成の大きさと batch-1 推論時間と VRAM を計測する"},
#   "処理": ["モデルを device に作る", "パラメータ数と MACs を数える", "推論時間を計測する", "CUDA の時だけ最大 VRAM を記録する"],
#   "引数": {"size": "大きさの名前", "spec": "ModelSpec", "device": "cpu / cuda", "warmup": "記録しない試行回数", "repeat": "記録する試行回数"},
#   "戻り値": {"row": "構成と計測値の辞書（CPU の vram_mb は None）"}
# }
def benchmark_spec(size: str, spec: ModelSpec, device: str, warmup: int, repeat: int) -> Dict[str, Any]:
    cuda = device.startswith("cuda")
    if cuda:
        torch.cuda.empty_cache()
        torch.cuda.reset_peak_memory_stats()
    model = build_model(spec).to(device)
    features = spec.in_shape[0] * spec.in_shape[1] * spec.in_shape[2]
    samples = measure_batch1_latency(
        model, features, warmup, repeat, sync=torch.cuda.synchronize if cuda else None
    )
    row: Dict[str, Any] = {
        "size": size,
        "block": spec.block,
        "expansion": spec.expansion,
        "kernel": spec.kernel,
        "se_ratio": spec.se_ratio,
        "width": spec.width,
        "depth": spec.depth,
        "params": count_parameters(model),
        "macs": count_macs(model, features),
        "vram_mb": torch.cuda.max_memory_allocated() / (1024 * 1024) if cuda else None,
    }
    row.update(latency_stats(samples))
    return row


# {
#   "責務": {"build_report": "計測行と任意の Elo から Dashboard 用の報告を作る"},
#   "処理": ["Elo がある構成に効率比を付ける", "Elo がある構成だけで時間と MACs の Pareto frontier を作る。Elo がなければ空にする"],
#   "引数": {"rows": "benchmark_spec の行", "device_name": "計測した装置の名前", "elo": "構成名から Elo 差（大会の結果）"},
#   "戻り値": {"report": "schema / device / rows / frontier_ms / frontier_macs の辞書"}
# }
def build_report(
    rows: Sequence[Dict[str, Any]], device_name: str, elo: Optional[Dict[str, float]] = None
) -> Dict[str, Any]:
    out = []
    for row in rows:
        row = dict(row, name=row_name(row))
        row["elo"] = None if elo is None else elo.get(row["name"])
        if row["elo"] is not None:
            row.update(efficiency_ratios(row["elo"], row["mean_ms"], row["macs"], row["vram_mb"]))
        out.append(row)
    rated = [r for r in out if r["elo"] is not None]
    return {
        "schema": REPORT_SCHEMA,
        "device": device_name,
        "rows": out,
        "frontier_ms": [p[0] for p in pareto_frontier([(r["name"], r["elo"], r["mean_ms"]) for r in rated])],
        "frontier_macs": [p[0] for p in pareto_frontier([(r["name"], r["elo"], r["macs"]) for r in rated])],
    }


# {
#   "責務": {"row_name": "計測行の構成を一意な名前にする"},
#   "処理": ["大きさ・ブロック・拡張率・カーネル・SE を連結する"],
#   "引数": {"row": "計測行"},
#   "戻り値": {"name": "構成名"}
# }
def row_name(row: Dict[str, Any]) -> str:
    return f"{row['size']}-{row['block']}-e{row['expansion']}-k{row['kernel']}-se{row['se_ratio']}"


# {
#   "責務": {"main": "引数の構成を順に計測して JSON を書く"},
#   "処理": ["CUDA が無いのに指定されたら失敗する", "1 構成ずつ計測する（重い処理を同時に走らせない）", "報告を出力する"],
#   "引数": {"argv": "コマンド引数"},
#   "戻り値": {"code": "終了コード"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="MBConv / Fused-MBConv の batch-1 計測")
    parser.add_argument("--device", default="cpu")
    parser.add_argument("--sizes", nargs="+", default=["S", "M", "L"], choices=tuple(PROPELLER_PRESETS))
    parser.add_argument("--expansions", nargs="+", type=int, default=list(EXPANSION_CONFIGS))
    parser.add_argument("--kernels", nargs="+", type=int, default=list(KERNEL_CONFIGS))
    parser.add_argument("--se-ratios", nargs="+", type=float, default=list(SE_CONFIGS))
    parser.add_argument("--warmup", type=int, default=10)  # 仮の値、Issue #399
    parser.add_argument("--repeat", type=int, default=100)  # 仮の値、Issue #399
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    if args.device.startswith("cuda") and not torch.cuda.is_available():
        parser.error("CUDA が使えません")
    name = torch.cuda.get_device_name() if args.device.startswith("cuda") else "cpu"
    specs = sweep_specs(args.sizes, MBCONV_BLOCKS, args.expansions, args.kernels, args.se_ratios)
    rows = [benchmark_spec(s, spec, args.device, args.warmup, args.repeat) for s, spec in specs]
    text = json.dumps(build_report(rows, name), ensure_ascii=False, indent=2, allow_nan=False)
    if args.output is None:
        print(text)
    else:
        args.output.write_text(text + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
