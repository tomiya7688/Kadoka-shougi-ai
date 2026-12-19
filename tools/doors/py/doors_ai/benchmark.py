"""Doorsへようこそ（#320）の計測: 構成ごとの学習・検証損失・遅延・パラメータ数を CPU で測り、固定条件の対局を行う。

GPU は未確認のため、この計測は CPU のみ。VRAM と GPU の時間は未計測と書く。
実行: python3 -m doors_ai.benchmark --tool <kadoka_doors_tool> --work <dir>
"""

from __future__ import annotations

import argparse
import json
import statistics
import time
from pathlib import Path
from typing import Any, Dict, List, Sequence

import numpy as np

from doors_ai.core import (
    DoorsTool,
    FULL_TRAIN_SIZES,
    POLICY_DIM,
    SIZE_PRESETS,
    direct_policy_move,
    encode_batch,
    load_model,
    selfplay_records,
)
from doors_ai.play import direct_player, match, random_player, search_player
from doors_ai.train import build_dataset, make_spec, policy_targets, train_run
from doors_ai.core import ModelHandle
from learning_core import device as device_module
from learning_core.models import build_model
from learning_core.trainer import CHECKPOINT_NAME

KINDS = ("resnet", "transformer", "residual_mlp")
SIZES = tuple(SIZE_PRESETS.keys())


# {
#   "責務": {"forward_flops": "1 局面の順伝播の演算量（FLOPs）を torch の数え上げで求める"},
#   "処理": ["FlopCounterMode の下で batch 1 の順伝播を 1 回行う", "合計の FLOPs を返す"],
#   "引数": {"handle": "ModelHandle"},
#   "戻り値": {"flops": "1 局面あたりの FLOPs（整数）"},
#   "副作用": "なし"
# }
def forward_flops(handle) -> int:
    from torch.utils.flop_counter import FlopCounterMode

    x = handle.torch.zeros((1, handle.spec.in_shape[0] * handle.spec.in_shape[1] * handle.spec.in_shape[2]))
    with FlopCounterMode(display=False) as counter:
        with handle.torch.no_grad():
            handle.model(x.to(handle.device))
    return int(counter.get_total_flops())


# {
#   "責務": {"measure_step": "1 ステップ（順伝播・逆伝播・更新）の時間と、GPU の最大メモリを測る（大きい構成の計測用）"},
#   "処理": ["実データの 64 行で、学習と同じ損失の 1 ステップを 3 回行う", "中央値の秒と、GPU なら最大メモリを返す"],
#   "引数": {"kind": "モデルの種類", "size": "大きさ", "records": "実データの局面レコード（64 行以上）", "device": "auto / cpu / gpu"},
#   "戻り値": {"step_seconds": "1 ステップの中央値（秒）", "device": "実際のデバイス名", "vram_mb": "GPU の最大メモリ（MB）。GPU 無しなら未計測の文字列"},
#   "副作用": "なし"
# }
def measure_step(kind: str, size: str, records, device: str = "auto") -> Dict[str, Any]:
    import torch

    from doors_ai.core import encode_batch
    from doors_ai.train import make_spec, policy_targets
    from learning_core import device as device_module
    from learning_core.models import build_model

    resolved = device_module.resolve_device(device)
    model = build_model(make_spec(kind, size)).to(resolved.torch_device)
    opt = torch.optim.AdamW(model.parameters(), lr=1e-3)
    batch = records[:64]
    x = torch.from_numpy(encode_batch(batch)).to(resolved.torch_device)
    pi = torch.from_numpy(policy_targets(batch)).to(resolved.torch_device)
    z = torch.tensor([float(r["z"]) for r in batch], dtype=torch.float32, device=resolved.torch_device)
    if resolved.torch_device.type == "cuda":
        torch.cuda.reset_peak_memory_stats(resolved.torch_device)
    samples = []
    for _ in range(4):
        started = time.perf_counter()
        logits, value = model(x)
        loss = -(pi * torch.log_softmax(logits, dim=1)).sum(dim=1).mean() + ((value - z) ** 2).mean()
        opt.zero_grad()
        loss.backward()
        opt.step()
        if resolved.torch_device.type == "cuda":
            torch.cuda.synchronize()
        samples.append(time.perf_counter() - started)
    samples = samples[1:]  # 最初の 1 回は初期化の分として捨てる
    if resolved.torch_device.type == "cuda":
        vram = round(torch.cuda.max_memory_allocated(resolved.torch_device) / 2**20, 1)
    else:
        vram = "未計測（GPU 未確認。CPU のみ）"
    return {"step_seconds": statistics.median(samples), "device": resolved.name, "vram_mb": vram}


# {
#   "責務": {"validation_metrics": "検証の局面で、方策の交差エントロピーと価値の平均二乗誤差を求める"},
#   "処理": ["入力を順伝播する", "方策は全行動の softmax で評価する", "価値は勝敗の z と比べる"],
#   "引数": {"handle": "ModelHandle", "records": "検証の局面レコード（z を含む）"},
#   "戻り値": {"policy_ce": "方策の交差エントロピー", "value_mse": "価値の平均二乗誤差"},
#   "副作用": "なし"
# }
def validation_metrics(handle, records: Sequence[Dict[str, Any]]) -> Dict[str, float]:
    logits, value = handle.evaluate(encode_batch(records))
    logits = logits.astype(np.float64)
    logits -= logits.max(axis=1, keepdims=True)
    log_probs = logits - np.log(np.exp(logits).sum(axis=1, keepdims=True))
    pi = policy_targets(records)
    z = np.array([float(r["z"]) for r in records])
    return {
        "policy_ce": float(-(pi * log_probs).sum(axis=1).mean()),
        "value_mse": float(((value.astype(np.float64) - z) ** 2).mean()),
    }


# {
#   "責務": {"measure_cost": "1 手の中央値の時間と、入力 256 行の順伝播の速さを CPU で測る"},
#   "処理": ["同じ局面で direct_policy_move を繰り返し、中央値を取る", "256 行の順伝播を繰り返し、行毎秒を求める"],
#   "引数": {"handle": "ModelHandle", "records": "測る局面レコード（1 以上）", "repeats": "繰り返し回数"},
#   "戻り値": {"decision_ms_median": "1 手の中央値（ミリ秒）", "rows_per_second": "256 行を順伝播する速さ"},
#   "副作用": "なし"
# }
def measure_cost(handle, records: Sequence[Dict[str, Any]], repeats: int = 20) -> Dict[str, float]:
    samples = []
    for i in range(repeats):
        record = records[i % len(records)]
        started = time.perf_counter()
        direct_policy_move(handle, record)
        samples.append(time.perf_counter() - started)
    batch = encode_batch(records[: min(256, len(records))])
    handle.evaluate(batch)
    started = time.perf_counter()
    for _ in range(3):
        handle.evaluate(batch)
    elapsed = (time.perf_counter() - started) / 3
    return {
        "decision_ms_median": 1000.0 * statistics.median(samples),
        "rows_per_second": batch.shape[0] / elapsed if elapsed > 0 else float("inf"),
    }


# {
#   "責務": {"run_benchmark": "全構成を学習して測り、最良の構成で固定条件の対局を行い、結果を JSON で残す"},
#   "処理": [
#     "自己対局を作り、学習と検証のシャードにする",
#     "種類と大きさの全組合せを学習し、検証損失・遅延・パラメータ数を測る",
#     "検証損失の合計が最小の構成を選ぶ",
#     "選んだ構成で、直接方策・固定予算探索・ランダムの対局を行う",
#     "historical.json に全チェックポイントの場所と測定値を残す"
#   ],
#   "引数": {
#     "tool": "kadoka_doors_tool の実行ファイル", "work": "作業ディレクトリ", "games": "自己対局の局数",
#     "max_plies": "自己対局と対局の最大手数", "epochs": "学習のエポック数", "seed": "乱数 seed",
#     "budget": "固定予算探索の評価局面数", "match_games": "対局の局数", "device": "auto / cpu / gpu"
#   },
#   "戻り値": {"result": "benchmark.json の内容（辞書）"},
#   "副作用": {"ファイルシステム": "data/・runs/・historical.json・benchmark.json を書く"},
#   "エラー": {"RuntimeError": "自己対局の生成に失敗した"}
# }
def run_benchmark(
    tool: str,
    work: Path,
    games: int,
    max_plies: int,
    epochs: int,
    seed: int,
    budget: int,
    match_games: int,
    device: str,
) -> Dict[str, Any]:
    work = Path(work)
    work.mkdir(parents=True, exist_ok=True)
    records = selfplay_records(tool, games, seed, max_plies)
    dataset = build_dataset(records, work / "data")
    val_rows = dataset["rows_val"]
    val_records = records[-val_rows:]

    rows: List[Dict[str, Any]] = []
    historical: List[Dict[str, Any]] = []
    for kind in KINDS:
        for size in SIZES:
            run_dir = work / "runs" / f"{kind}_{size}"
            if size in FULL_TRAIN_SIZES:
                run = train_run(kind, size, work / "data", run_dir, epochs, seed, device)
                handle = load_model(run_dir, device=device)
                train_seconds = run["train_seconds"]
                device_name = run["device"]["name"]
                gpu_checked = run["gpu_checked"]
                metrics = validation_metrics(handle, val_records)
                historical.append({"run": f"{kind}_{size}", "checkpoint": str(run_dir / CHECKPOINT_NAME), **metrics})
            else:
                # 大きい構成は全量学習をせず、同じ構造の未学習モデルで計測だけ行う（#320）
                spec = make_spec(kind, size)
                resolved = device_module.resolve_device(device)
                model = build_model(spec).to(resolved.torch_device)
                handle = ModelHandle(model=model, torch=resolved.torch, device=resolved.torch_device, spec=spec)
                train_seconds = None
                device_name = resolved.name
                gpu_checked = resolved.name == "gpu"
                metrics = {"policy_ce": None, "value_mse": None, "note": "全量学習なし（1 ステップの計測のみ）"}
            params = int(sum(p.numel() for p in handle.model.parameters()))
            cost = measure_cost(handle, val_records)
            step = measure_step(kind, size, val_records, device)
            row = {
                "kind": kind,
                "size": size,
                "params": params,
                "flops_per_position": forward_flops(handle),
                "train_seconds": train_seconds,
                "device": device_name,
                "gpu_checked": gpu_checked,
                "step_seconds_batch64": step["step_seconds"],
                "vram_mb": step["vram_mb"],
                **metrics,
                **cost,
            }
            rows.append(row)

    # 全量学習をした構成だけを選ぶ（large・experimental は未学習のため対象外）
    best_candidates = [r for r in rows if r["policy_ce"] is not None]
    best = min(best_candidates, key=lambda r: (r["policy_ce"] + r["value_mse"], r["kind"], r["size"]))
    best_handle = load_model(work / "runs" / f"{best['kind']}_{best['size']}", device=device)

    matches = []
    if match_games > 0:
        tool_proc = DoorsTool(tool)
        try:
            matches.append(match(tool_proc, direct_player(best_handle), random_player(), match_games, seed, max_plies))
            matches.append(
                match(tool_proc, search_player(best_handle, budget), random_player(), match_games, seed, max_plies)
            )
            matches.append(
                match(tool_proc, search_player(best_handle, budget), direct_player(best_handle), match_games, seed, max_plies)
            )
        finally:
            tool_proc.close()

    result = {
        "issue": 320,
        "dataset": dataset,
        "policy_dim": POLICY_DIM,
        "best": {"kind": best["kind"], "size": best["size"]},
        "runs": rows,
        "matches": matches,
        "notes": [
            "GPU は未確認。計測は CPU のみで、GPU の速さ・VRAM は未計測",
            "データはランダム方策の自己対局のみ（この関数の範囲。Expert Iteration は experiment.py）",
            "large・experimental は全量学習をせず、1 ステップの計測のみ",
            "固定予算探索の予算と最大手数は #320 の初期値",
        ],
    }
    (work / "historical.json").write_text(json.dumps(historical, ensure_ascii=False, indent=2), encoding="utf-8")
    (work / "benchmark.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return result


# {
#   "責務": {"main": "ベンチマークの CLI 入口"},
#   "処理": ["引数を読む", "run_benchmark を呼ぶ", "結果の要約を標準出力へ出す"],
#   "引数": {"argv": "引数列。None なら sys.argv"},
#   "戻り値": {"exit_code": "成功は 0"},
#   "副作用": {"ファイルシステム": "作業ディレクトリへ書く"}
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Doorsへようこそ（#320）の CPU ベンチマーク")
    parser.add_argument("--tool", required=True)
    parser.add_argument("--work", required=True)
    parser.add_argument("--games", type=int, default=40)
    parser.add_argument("--max-plies", type=int, default=120)
    parser.add_argument("--epochs", type=int, default=2)
    parser.add_argument("--seed", type=int, default=320)
    parser.add_argument("--budget", type=int, default=8)
    parser.add_argument("--match-games", type=int, default=10)
    parser.add_argument("--device", default="auto")
    args = parser.parse_args(argv)
    result = run_benchmark(
        args.tool, Path(args.work), args.games, args.max_plies, args.epochs, args.seed,
        args.budget, args.match_games, args.device,
    )
    print(json.dumps({"best": result["best"], "matches": result["matches"]}, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
