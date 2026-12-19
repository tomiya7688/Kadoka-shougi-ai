"""Doorsへようこそ（#320）の学習: ランダム自己対局のデータをシャードにし、learning_core で学習する。

データは「ランダム方策の自己対局」だけで、モデル方策による自己対局（Expert Iteration）は未実装（#320）。
方策の目標は合法手の一様分布、価値の目標は自己対局の勝敗（手番側の視点）。
"""

from __future__ import annotations

import json
import time
from dataclasses import asdict
from pathlib import Path
from typing import Any, Dict, List, Sequence

import numpy as np

from doors_ai.core import IN_SHAPE, POLICY_DIM, SIZE_PRESETS, encode_batch
from learning_core import device as device_module
from learning_core import trainer
from learning_core.curriculum import Group, Stage
from learning_core.dataset_stream import SOURCE_LIGHT, ShardSet, write_shard
from learning_core.models import ModelSpec

# 1 シャードの行数。#320 の初期値（メモリに収まる小さな値）
ROWS_PER_SHARD = 512
# 検証に使う割合（末尾の行）。#320 の初期値
VAL_FRACTION = 0.1


# {
#   "責務": {"policy_targets": "方策の目標行列を作る（探索由来の pi があればそれ、無ければ合法手の一様分布）"},
#   "処理": ["pi があれば、その確率を正規化して置く", "無ければ合法手の番号へ 1/len を置く"],
#   "引数": {"records": "局面レコードの列"},
#   "戻り値": {"pi": "(N, POLICY_DIM) の float32 行列"},
#   "副作用": "なし"
# }
def policy_targets(records: Sequence[Dict[str, Any]]) -> np.ndarray:
    pi = np.zeros((len(records), POLICY_DIM), dtype=np.float32)
    for row, record in enumerate(records):
        if "pi" in record:
            # 探索由来の目標（[行動番号, 確率] の組の一覧）。合計 1 に正規化する
            total = 0.0
            for index, prob in record["pi"]:
                pi[row, index] = prob
                total += prob
            if total > 0:
                pi[row] /= total
            continue
        legal = record["legal"]
        if legal:
            pi[row, legal] = 1.0 / len(legal)
    return pi


# {
#   "責務": {"build_dataset": "自己対局のレコードを、学習用と検証用のシャードに書く"},
#   "処理": [
#     "レコードを平面の入力・方策の目標・価値の目標に変換する",
#     "末尾 VAL_FRACTION を検証に分ける",
#     "ROWS_PER_SHARD ごとに npz へ書く",
#     "件数を dataset.json に書く"
#   ],
#   "引数": {"records": "局面レコードの列（z を含む）", "out_dir": "シャードの出力先"},
#   "戻り値": {"summary": "件数と各シャードのパスを持つ辞書"},
#   "副作用": {"ファイルシステム": "npz と dataset.json を書く"},
#   "エラー": {"ValueError": "レコードが空、または学習と検証のどちらも 1 行に満たない"}
# }
def build_dataset(records: Sequence[Dict[str, Any]], out_dir: Path) -> Dict[str, Any]:
    if not records:
        raise ValueError("レコードが空です")
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    val_rows = max(1, int(len(records) * VAL_FRACTION))
    train_records, val_records = records[:-val_rows], records[-val_rows:]
    if not train_records:
        raise ValueError("学習に使う行がありません")

    def write_split(split: str, part: Sequence[Dict[str, Any]]) -> List[str]:
        paths = []
        for start in range(0, len(part), ROWS_PER_SHARD):
            chunk = part[start : start + ROWS_PER_SHARD]
            x = encode_batch(chunk)
            pi = policy_targets(chunk)
            v = np.array([float(r["z"]) for r in chunk], dtype=np.float32)
            path = out_dir / f"{split}_{start // ROWS_PER_SHARD:05d}.npz"
            write_shard(path, x, pi, v)
            paths.append(str(path))
        return paths

    train_paths = write_split("train", train_records)
    val_paths = write_split("val", val_records)
    summary = {
        "rows_train": len(train_records),
        "rows_val": len(val_records),
        "train_shards": train_paths,
        "val_shards": val_paths,
        "source": SOURCE_LIGHT,
        "policy": "合法手の一様分布（ランダム方策の自己対局）",
        "value": "自己対局の勝敗（手番側の視点、+1/0/-1）",
        "rows_per_shard": ROWS_PER_SHARD,
        "val_fraction": VAL_FRACTION,
    }
    (out_dir / "dataset.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
    return summary


# {
#   "責務": {"make_spec": "大きさの名前と種類から ModelSpec を作る"},
#   "処理": ["SIZE_PRESETS から幅・深さ・ヘッド数を取る", "入力の形と方策の次元を入れる"],
#   "引数": {"kind": "resnet / transformer / residual_mlp", "size": "tiny / small / standard"},
#   "戻り値": {"spec": "ModelSpec"},
#   "エラー": {"KeyError": "未知の大きさ"}
# }
def make_spec(kind: str, size: str) -> ModelSpec:
    preset = SIZE_PRESETS[size]
    return ModelSpec(
        kind=kind,
        in_shape=IN_SHAPE,
        policy_dim=POLICY_DIM,
        width=preset["width"],
        depth=preset["depth"],
        heads=preset["heads"],
    )


# {
#   "責務": {"train_run": "1 つの構成を learning_core で学習し、実行ディレクトリに結果を残す"},
#   "処理": [
#     "デバイスを解決する（既定 auto。GPU が無ければ CPU のフォールバック）",
#     "model.json に仕様を書く",
#     "学習用シャードを 1 段階の計画にして trainer.train を呼ぶ",
#     "結果（履歴・デバイス・所要時間）を run.json に書く"
#   ],
#   "引数": {
#     "kind": "モデルの種類",
#     "size": "大きさの名前",
#     "data_dir": "build_dataset の出力先",
#     "run_dir": "学習結果の出力先",
#     "epochs": "エポック数（#320 の初期値を呼び出し側が決める）",
#     "seed": "乱数 seed",
#     "device": "auto / cpu / gpu"
#   },
#   "戻り値": {"run": "run.json の内容（辞書）"},
#   "副作用": {"ファイルシステム": "model.json・checkpoint.pt・run.json を書く"},
#   "エラー": {"ValueError": "データが無い、または検証シャードが無い"}
# }
def train_run(kind: str, size: str, data_dir: Path, run_dir: Path, epochs: int, seed: int, device: str = "auto") -> Dict[str, Any]:
    data_dir, run_dir = Path(data_dir), Path(run_dir)
    dataset = json.loads((data_dir / "dataset.json").read_text(encoding="utf-8"))
    run_dir.mkdir(parents=True, exist_ok=True)
    spec = make_spec(kind, size)
    raw = asdict(spec)
    raw["in_shape"] = list(spec.in_shape)
    (run_dir / "model.json").write_text(json.dumps(raw, ensure_ascii=False, indent=2), encoding="utf-8")

    resolved = device_module.resolve_device(device)
    config = trainer.TrainConfig(spec=spec, seed=seed)
    shards = ShardSet([Path(p) for p in dataset["train_shards"]], SOURCE_LIGHT)
    stages = [Stage("selfplay", epochs, (Group(shards),))]

    started = time.perf_counter()
    result = trainer.train(config, stages, device=resolved, ckpt_dir=run_dir)
    elapsed = time.perf_counter() - started

    run = {
        "kind": kind,
        "size": size,
        "seed": seed,
        "epochs": epochs,
        "train_seconds": round(elapsed, 3),
        "device": result["device"],
        "gpu_checked": resolved.name == "gpu",
        "history": result["history"],
        "params_sha256": result["params_sha256"],
        "completed": result["completed"],
    }
    (run_dir / "run.json").write_text(json.dumps(run, ensure_ascii=False, indent=2), encoding="utf-8")
    return run
