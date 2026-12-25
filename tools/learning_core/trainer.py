"""学習ループ。チェックポイントの保存と再開、結果の JSON 出力。"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence

import numpy as np

from .budget import ResourceBudget
from .curriculum import Stage, build_two_stage_plan, expand_epochs, iter_epoch_chunks
from .dataset_stream import SOURCE_LIGHT, SOURCE_OFFICIAL, ShardSet
from .device import Device, resolve_device
from .models import KINDS, ModelSpec, build_model

CHECKPOINT_NAME = "checkpoint.pt"  # torch.save 形式のため .pt（#325）


# {
#   "責務": {"TrainConfig": "学習の設定（モデル・学習率・バッチ・塊・seed）を保持する"},
#   "フィールド": {
#     "spec": "モデルの種類と大きさ",
#     "seed": "初期化・並べ替えの seed",
#     "lr": "AdamW の学習率",
#     "weight_decay": "AdamW の重み減衰",
#     "batch_size": "ミニバッチの行数",
#     "chunk_rows": "ストレージから読む 1 塊の最大行数",
#     "value_weight": "損失での価値項の重み",
#     "grad_clip": "勾配ノルムの上限",
#     "amp": "GPU で bf16 の自動混合精度を使うか"
#   },
#   "補足": ["lr・weight_decay・batch_size・chunk_rows・grad_clip の既定値は初期値で、実データでの調整は Issue #428 で行う"]
# }
@dataclass(frozen=True)
class TrainConfig:
    spec: ModelSpec
    seed: int
    lr: float = 1e-3  # 初期値、Issue #428
    weight_decay: float = 1e-4  # 初期値、Issue #428
    batch_size: int = 256  # 初期値、Issue #428
    chunk_rows: int = 4096  # 初期値、Issue #428
    value_weight: float = 1.0
    grad_clip: float = 1.0  # 初期値、Issue #428
    amp: bool = True

    # {"責務": {"to_dict": "JSON 用の辞書にする"}, "処理": ["spec を辞書にして全体を辞書化する"], "引数": {}, "戻り値": {"record": "辞書"}}
    def to_dict(self) -> dict:
        d = asdict(self)
        d["spec"] = self.spec.to_dict()
        return d


# {
#   "責務": {"_fingerprint": "設定と計画から、再開可否の判定に使う指紋を作る"},
#   "処理": ["設定と各エポックのシャード・割合を JSON にして SHA-256 を取る"],
#   "引数": {"config": "設定", "epochs": "展開済みエポック列", "chunk_rows": "実効の塊行数"},
#   "戻り値": {"digest": "16 進文字列"}
# }
def _fingerprint(config: TrainConfig, epochs: list, chunk_rows: int) -> str:
    body = {
        "config": {**config.to_dict(), "chunk_rows": chunk_rows},
        "epochs": [
            [name, [[[str(p) for p in g.shards.paths], g.shards.source, g.keep_ratio] for g in groups]]
            for name, groups in epochs
        ],
    }
    return hashlib.sha256(json.dumps(body, sort_keys=True).encode("utf-8")).hexdigest()


# {
#   "責務": {"params_digest": "モデル状態全体の SHA-256 を返す（再現性の確認用）"},
#   "処理": ["state_dict を名前順に CPU の numpy 化して連結しハッシュする"],
#   "引数": {"model": "nn.Module"},
#   "戻り値": {"digest": "16 進文字列"}
# }
def params_digest(model: Any) -> str:
    h = hashlib.sha256()
    state = model.state_dict()
    for name in sorted(state):
        h.update(name.encode("utf-8"))
        h.update(np.ascontiguousarray(state[name].detach().float().cpu().numpy()).tobytes())
    return h.hexdigest()


# {
#   "責務": {"save_checkpoint": "モデル・最適化器・進捗をチェックポイントへ原子的に書く"},
#   "処理": ["torch.save で一時ファイルへ書く", "os.replace で置き換える"],
#   "引数": {"path": "保存先", "device": "デバイス", "model": "モデル", "opt": "最適化器", "meta": "進捗の辞書"},
#   "戻り値": [],
#   "副作用": {"ファイルシステム": "チェックポイントを書く"},
#   "補足": ["meta は JSON 文字列で保存し、読み込みを weights_only=True にできるようにする"]
# }
def save_checkpoint(path: Path, device: Device, model: Any, opt: Any, meta: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    device.torch.save(
        {"model": model.state_dict(), "opt": opt.state_dict(), "meta": json.dumps(meta)}, tmp
    )
    os.replace(tmp, path)


# {
#   "責務": {"load_checkpoint": "チェックポイントを読み、モデルと最適化器へ戻して進捗を返す"},
#   "処理": ["weights_only で読む", "モデルと最適化器の状態を戻す"],
#   "引数": {"path": "チェックポイント", "device": "デバイス", "model": "モデル", "opt": "最適化器"},
#   "戻り値": {"meta": "保存時の進捗の辞書"},
#   "副作用": {"model": "重みを置き換える", "opt": "状態を置き換える"}
# }
def load_checkpoint(path: Path, device: Device, model: Any, opt: Any) -> dict:
    data = device.torch.load(path, map_location=device.torch_device, weights_only=True)
    model.load_state_dict(data["model"])
    opt.load_state_dict(data["opt"])
    return json.loads(data["meta"])


# {
#   "責務": {"train": "段階計画に沿って学習し、エポックごとにチェックポイントを保存して結果を返す"},
#   "処理": [
#     "デバイス・資源上限から実効の塊行数を決める",
#     "計画を 1 エポックずつに展開し、指紋を作る",
#     "seed を固定してモデルを作り、チェックポイントがあれば指紋を確かめて再開する",
#     "エポックごとに塊を読み、塊内を並べ替えてミニバッチで更新する（GPU なら bf16 の自動混合精度）",
#     "エポックの終わりにチェックポイントを保存する",
#     "結果の辞書を返す"
#   ],
#   "引数": {
#     "config": "学習設定",
#     "stages": "段階の一覧",
#     "device": "デバイス。None なら自動選択",
#     "ckpt_dir": "チェックポイントの置き場",
#     "budget": "資源の上限。None なら塊の行数を制限しない",
#     "max_epochs_this_run": "この実行で進める最大エポック数。None なら最後まで"
#   },
#   "戻り値": {"result": "設定・デバイス・履歴・最終重みのハッシュ・完了の有無を持つ辞書"},
#   "副作用": {"ファイルシステム": "チェックポイントを書く"},
#   "エラー": {"ValueError": "チェックポイントの指紋が今回の設定・計画と一致しない"},
#   "補足": ["保存はエポック単位。再開すると、途中のエポックは最初からやり直す。同じ設定・同じスレッド数の CPU 実行では一括実行と結果が一致する"]
# }
def train(
    config: TrainConfig,
    stages: Sequence[Stage],
    device: Optional[Device] = None,
    ckpt_dir: Optional[Path] = None,
    budget: Optional[ResourceBudget] = None,
    max_epochs_this_run: Optional[int] = None,
) -> dict:
    device = device or resolve_device()
    torch = device.torch
    chunk_rows = config.chunk_rows
    if budget is not None:
        c, h, w = config.spec.in_shape
        chunk_rows = min(chunk_rows, budget.max_chunk_rows(4 * (c * h * w + config.spec.policy_dim + 1)))
    epochs = expand_epochs(stages)
    fingerprint = _fingerprint(config, epochs, chunk_rows)
    torch.manual_seed(config.seed)
    model = build_model(config.spec).to(device.torch_device)
    opt = torch.optim.AdamW(model.parameters(), lr=config.lr, weight_decay=config.weight_decay)
    use_amp = config.amp and device.name == "gpu"
    history: List[Dict[str, Any]] = []
    start_epoch = 0
    resumed_from: Optional[int] = None
    ckpt_path = Path(ckpt_dir) / CHECKPOINT_NAME if ckpt_dir is not None else None
    if ckpt_path is not None and ckpt_path.exists():
        meta = load_checkpoint(ckpt_path, device, model, opt)
        if meta["fingerprint"] != fingerprint:
            raise ValueError("チェックポイントの設定・計画が今回と一致しません")
        start_epoch = int(meta["epochs_done"])
        history = meta["history"]
        resumed_from = start_epoch
    ran = 0
    for epoch_index in range(start_epoch, len(epochs)):
        if max_epochs_this_run is not None and ran >= max_epochs_this_run:
            break
        stage_name, groups = epochs[epoch_index]
        model.train()
        total_loss, rows_seen, steps = 0.0, 0, 0
        sources: Dict[str, int] = {SOURCE_LIGHT: 0, SOURCE_OFFICIAL: 0}
        for chunk_index, chunk in enumerate(iter_epoch_chunks(groups, chunk_rows, epoch_index, config.seed)):
            rng = np.random.default_rng([config.seed, epoch_index, chunk_index, 7])
            order = rng.permutation(chunk.rows())
            for start in range(0, len(order), config.batch_size):
                idx = order[start : start + config.batch_size]
                x = torch.from_numpy(chunk.x[idx]).to(device.torch_device)
                pi = torch.from_numpy(chunk.pi[idx]).to(device.torch_device)
                v = torch.from_numpy(chunk.v[idx]).to(device.torch_device)
                with torch.autocast(device_type=device.torch_device.type, dtype=torch.bfloat16, enabled=use_amp):
                    logits, value = model(x)
                # 損失は float32 で計算する
                log_probs = torch.log_softmax(logits.float(), dim=1)
                policy_loss = -(pi * log_probs).sum(dim=1).mean()
                value_loss = ((value.float() - v) ** 2).mean()
                loss = policy_loss + config.value_weight * value_loss
                opt.zero_grad(set_to_none=True)
                loss.backward()
                torch.nn.utils.clip_grad_norm_(model.parameters(), config.grad_clip)
                opt.step()
                total_loss += float(loss.detach()) * len(idx)
                steps += 1
            rows_seen += chunk.rows()
            sources[chunk.source] += chunk.rows()
        history.append(
            {
                "epoch": epoch_index,
                "stage": stage_name,
                "rows": rows_seen,
                "rows_by_source": sources,
                "steps": steps,
                "mean_loss": total_loss / max(1, rows_seen),
            }
        )
        ran += 1
        if ckpt_path is not None:
            save_checkpoint(
                ckpt_path, device, model, opt,
                {"fingerprint": fingerprint, "epochs_done": epoch_index + 1, "history": history},
            )
    done = start_epoch + ran
    return {
        "config": {**config.to_dict(), "chunk_rows_effective": chunk_rows},
        "device": device.describe(),
        "budget": budget.to_dict() if budget is not None else None,
        "epochs_total": len(epochs),
        "epochs_done": done,
        "completed": done >= len(epochs),
        "resumed_from_epoch": resumed_from,
        "history": history,
        "params_sha256": params_digest(model),
    }


# {
#   "責務": {"main": "CLI。軽量・公式のデータ置き場から段階学習を実行し、結果を JSON で書く"},
#   "処理": ["引数を読む", "資源の上限を環境変数に適用する", "段階計画を作る", "train を呼ぶ", "結果を JSON で出す"],
#   "引数": {"argv": "引数列。None なら sys.argv"},
#   "戻り値": {"exit_code": "成功は 0、入力エラーは 2"},
#   "副作用": {"ファイルシステム": "チェックポイントと結果 JSON を書く", "環境変数": "資源の上限を書く"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    from .budget import apply_budget, budget_from_environ

    p = argparse.ArgumentParser(description="段階学習を実行する")
    p.add_argument("--light-dir", type=Path, required=True, help="軽量リーグ由来の npz の置き場")
    p.add_argument("--official-dir", type=Path, required=True, help="公式リーグ由来の npz の置き場")
    p.add_argument("--kind", choices=KINDS, required=True)
    p.add_argument("--in-shape", type=int, nargs=3, metavar=("C", "H", "W"), required=True)
    p.add_argument("--policy-dim", type=int, required=True)
    p.add_argument("--width", type=int, default=64)
    p.add_argument("--depth", type=int, default=4)
    p.add_argument("--heads", type=int, default=4)
    p.add_argument("--expansion", type=int, default=4, help="MBConv の拡張率（2 / 4 / 6 で比較、Issue #399）")
    p.add_argument("--kernel", type=int, default=3, help="MBConv の奇数カーネル（3 / 5 / 7 で比較、Issue #399）")
    p.add_argument("--se-ratio", type=float, default=0.25, help="SE の縮小率。0 で SE なし（Issue #399）")
    p.add_argument("--block", choices=["mbconv", "fused_mbconv"], default="mbconv", help="MBConv の種類（Issue #399）")
    p.add_argument("--lr", type=float, default=1e-3)
    p.add_argument("--batch-size", type=int, default=256)
    p.add_argument("--chunk-rows", type=int, default=4096)
    p.add_argument("--seed", type=int, required=True)
    p.add_argument("--light-epochs", type=int, required=True)
    p.add_argument("--official-epochs", type=int, required=True)
    p.add_argument("--light-replay-ratio", type=float, required=True)
    p.add_argument("--device", choices=["auto", "cpu", "gpu"], default=None)
    p.add_argument("--threads", type=int, default=None)
    p.add_argument("--memory-mb", type=int, default=None)
    p.add_argument("--work-dir", type=Path, default=None)
    p.add_argument("--ckpt-dir", type=Path, default=None)
    p.add_argument("--result", type=Path, required=True)
    args = p.parse_args(argv)
    budget = budget_from_environ()
    budget = ResourceBudget(
        threads=args.threads or budget.threads,
        memory_limit_mb=args.memory_mb or budget.memory_limit_mb,
        work_dir=args.work_dir or budget.work_dir,
    )
    apply_budget(budget)
    try:
        stages = build_two_stage_plan(
            ShardSet.from_directory(args.light_dir, SOURCE_LIGHT),
            ShardSet.from_directory(args.official_dir, SOURCE_OFFICIAL),
            args.light_epochs, args.official_epochs, args.light_replay_ratio,
        )
        spec = ModelSpec(
            args.kind, tuple(args.in_shape), args.policy_dim, args.width, args.depth, args.heads,
            expansion=args.expansion, kernel=args.kernel, se_ratio=args.se_ratio, block=args.block,
        )
        config = TrainConfig(
            spec=spec, seed=args.seed, lr=args.lr, batch_size=args.batch_size,
            chunk_rows=args.chunk_rows,
        )
        result = train(
            config, stages, resolve_device(args.device),
            args.ckpt_dir or budget.work_dir / "ckpt", budget,
        )
    except ValueError as error:
        print(f"入力エラー: {error}", file=sys.stderr)
        return 2
    args.result.parent.mkdir(parents=True, exist_ok=True)
    args.result.write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
