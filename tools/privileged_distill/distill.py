"""Rich-target distillation: 教師の soft policy・価値・不確実性と自己対局結果を別 loss で生徒へ蒸留する（Issue #316）。

learning_core.trainer.train は方策 CE と価値 MSE の固定損失なので、ここでは損失だけを拡張します。
塊読み・デバイス選択・資源上限・チェックポイント・パラメータ要約は learning_core の部品を使います。
"""

from __future__ import annotations

import hashlib
import json
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np
import torch

_TOOLS = Path(__file__).resolve().parents[1]
if str(_TOOLS) not in sys.path:
    sys.path.insert(0, str(_TOOLS))

from learning_core.budget import ResourceBudget, apply_budget  # noqa: E402
from learning_core.device import Device, resolve_device  # noqa: E402
from learning_core.trainer import load_checkpoint, params_digest, save_checkpoint  # noqa: E402

from .dataset import read_student_shard  # noqa: E402
from .native import dot_rows  # noqa: E402
from .student import StudentNet  # noqa: E402

CHECKPOINT_NAME = "yuna_student_checkpoint.npz"


# {
#   "責務": {"DistillConfig": "蒸留の設定（損失の重み・最適化・モデルの形）"},
#   "処理": ["値を保持する。損失の重みは教師と自己対局結果で別に持つ"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "n_in": "入力次元", "policy_dim": "方策次元", "width": "幅", "depth": "残差ブロック数", "seed": "乱数の種",
#     "lr": "学習率（初期値、Issue #428）", "weight_decay": "重み減衰（初期値、Issue #428）",
#     "batch_size": "バッチ（初期値、Issue #428）", "grad_clip": "勾配のノルム上限（初期値、Issue #428）",
#     "w_policy": "教師方策 KL の重み", "w_value": "教師価値の重み", "w_result": "自己対局結果の別 loss の重み",
#     "w_unc": "不確実性の重み"
#   }
# }
@dataclass(frozen=True)
class DistillConfig:
    n_in: int
    policy_dim: int
    width: int = 8
    depth: int = 1
    seed: int = 0
    lr: float = 1e-3
    weight_decay: float = 1e-4
    batch_size: int = 256
    grad_clip: float = 1.0
    w_policy: float = 1.0
    w_value: float = 1.0
    w_result: float = 0.5
    w_unc: float = 0.1

    # {
    #   "責務": {"to_dict": "JSON に書ける辞書にする"},
    #   "処理": ["dataclass を辞書にする"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def to_dict(self) -> Dict[str, Any]:
        return asdict(self)


# {
#   "責務": {"DistillStage": "段階学習の 1 段（名前・エポック数・使う shard）"},
#   "処理": ["値を保持する。段の中で shard を順に読む"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {"name": "段の名前", "epochs": "エポック数", "shards": "使う shard のパス"}
# }
@dataclass(frozen=True)
class DistillStage:
    name: str
    epochs: int
    shards: Tuple[Path, ...]


# {
#   "責務": {"distill_loss": "教師の方策・教師の価値・自己対局結果・不確実性の損失を別々に計算する"},
#   "処理": [
#     "方策は学習重み付きの KL(教師 || 生徒) とする",
#     "教師価値は学習重み付きの二乗誤差とする",
#     "自己対局結果は NaN の行を除いて別の二乗誤差とする",
#     "不確実性は教師の不一致と価値の標準偏差の和への回帰とする"
#   ],
#   "引数": {"logits": "方策 logits", "value": "価値", "unc": "不確実性", "batch": "pi・v・result・weight・unc の辞書", "config": "DistillConfig"},
#   "戻り値": {"terms": "損失項の辞書（total を含む）"}
# }
def distill_loss(logits: torch.Tensor, value: torch.Tensor, unc: torch.Tensor, batch: Dict[str, torch.Tensor], config: DistillConfig) -> Dict[str, torch.Tensor]:
    log_q = torch.log_softmax(logits, dim=1)
    pi = batch["pi"]
    kl = (pi * (torch.log(pi.clamp_min(1e-12)) - log_q)).sum(dim=1)
    w = batch["weight"]
    policy = (w * kl).mean()
    value_teacher = (w * (value - batch["v"]) ** 2).mean()
    result = batch["result"]
    mask = ~torch.isnan(result)
    clean = torch.where(mask, result, torch.zeros_like(result))
    count = mask.sum().clamp_min(1)
    value_result = (((value - clean) ** 2) * mask).sum() / count
    unc_loss = ((unc - batch["unc"]) ** 2).mean()
    total = config.w_policy * policy + config.w_value * value_teacher + config.w_result * value_result + config.w_unc * unc_loss
    return {"total": total, "policy_kl": policy, "value_teacher": value_teacher, "value_result": value_result, "uncertainty": unc_loss}


# {
#   "責務": {"evaluate_kl": "保存済みの shard 群で、生徒の方策と教師の soft policy の平均 KL を計算する"},
#   "処理": [
#     "各 shard の入力で生徒の logits を求め、log_softmax を取る",
#     "KL = sum p log p − sum p log q の第 2 項を SIMD 内積（dot_rows）で計算する",
#     "全行の平均を返す"
#   ],
#   "引数": {"model": "StudentNet", "shard_paths": "shard のパス列"},
#   "戻り値": {"kl": "平均 KL（行数 0 なら 0.0）"}
# }
def evaluate_kl(model: StudentNet, shard_paths: Sequence[Path]) -> float:
    model.eval()
    total = 0.0
    rows = 0
    for path in shard_paths:
        arrays = read_student_shard(path)
        with torch.no_grad():
            logits, _, _ = model(torch.as_tensor(arrays["x"], dtype=torch.float32))
            log_q = torch.log_softmax(logits, dim=1).numpy()
        pi = arrays["pi"].astype(np.float64)
        entropy_term = (pi * np.log(np.clip(pi, 1e-12, None))).sum(axis=1)
        cross_term = dot_rows(pi.astype(np.float32), log_q.astype(np.float32)).astype(np.float64)
        total += float((entropy_term - cross_term).sum())
        rows += int(pi.shape[0])
    return 0.0 if rows == 0 else total / rows


# {
#   "責務": {"_autocast": "GPU の時だけ bf16 の自動混合精度の文脈を返す（CPU では何もしない）"},
#   "処理": ["デバイスが gpu なら bf16 の autocast を有効にし、cpu なら無効の文脈を返す", "損失は呼出し側で float32 に戻す"],
#   "引数": {"torch_module": "torch", "device": "learning_core の Device"},
#   "戻り値": {"context": "with で使う文脈"}
# }
def _autocast(torch_module: Any, device: Device):
    enabled = device.name == "gpu"
    return torch_module.autocast(device_type=device.torch_device.type, dtype=torch_module.bfloat16, enabled=enabled)


# {
#   "責務": {"_plan_fingerprint": "設定と段階計画から再開用の指紋を作る（違えば再開を拒否する）"},
#   "処理": ["設定・段の名前・エポック・shard の名前を JSON にして SHA-256 を取る"],
#   "引数": {"config": "DistillConfig", "stages": "段階の列"},
#   "戻り値": {"fingerprint": "16 進数の指紋"}
# }
def _plan_fingerprint(config: DistillConfig, stages: Sequence[DistillStage]) -> str:
    plan = [{"name": s.name, "epochs": s.epochs, "shards": [p.name for p in s.shards]} for s in stages]
    text = json.dumps({"config": config.to_dict(), "plan": plan}, sort_keys=True)
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


# {
#   "責務": {"_batches": "shard の行を並べ替えてミニバッチに分ける"},
#   "処理": ["乱数で行の順番を決め、batch_size ごとに切る"],
#   "引数": {"rows": "行数", "batch_size": "バッチの大きさ", "rng": "乱数生成器"},
#   "戻り値": {"batches": "行の添字配列の列"}
# }
def _batches(rows: int, batch_size: int, rng: np.random.Generator) -> List[np.ndarray]:
    order = rng.permutation(rows)
    return [order[i : i + batch_size] for i in range(0, rows, batch_size)]


# {
#   "責務": {"train_student": "段階計画に沿って生徒を蒸留学習し、エポックごとに保存して結果を返す"},
#   "処理": [
#     "デバイスを選び（GPU が無ければ CPU）、資源上限があれば環境変数へ適用する",
#     "段階計画を 1 エポックずつに展開し、指紋を作る",
#     "チェックポイントがあれば指紋を照合して続きから学習する",
#     "エポックごとに shard を順に読み、ミニバッチで損失を別々に計算して更新する",
#     "エポックの終わりにチェックポイントを保存する"
#   ],
#   "引数": {"config": "DistillConfig", "stages": "段階の列", "requested_device": "auto・cpu・gpu（省略時は環境変数）", "ckpt_dir": "チェックポイント置き場", "budget": "資源上限（省略可）", "max_epochs_this_run": "今回だけ進める上限"},
#   "戻り値": {"result": "デバイス・損失の履歴・パラメータ要約・完了の有無を含む辞書"},
#   "副作用": ["ckpt_dir にチェックポイントを書く", "資源上限があれば環境変数を書き換える"],
#   "エラー": {"ValueError": "指紋が一致しない・段が空"}
# }
def train_student(
    config: DistillConfig,
    stages: Sequence[DistillStage],
    requested_device: Optional[str] = None,
    ckpt_dir: Optional[Path] = None,
    budget: Optional[ResourceBudget] = None,
    max_epochs_this_run: Optional[int] = None,
) -> Dict[str, Any]:
    if not stages:
        raise ValueError("段階が空です")
    if budget is not None:
        apply_budget(budget)
    device: Device = resolve_device(requested_device)
    tc = device.torch
    row_bytes = 4 * (config.n_in + config.policy_dim + 4)
    batch_size = config.batch_size if budget is None else min(config.batch_size, budget.max_chunk_rows(row_bytes))
    plan: List[Tuple[str, Tuple[Path, ...]]] = []
    for stage in stages:
        plan.extend([(stage.name, stage.shards)] * stage.epochs)
    total = len(plan)
    fingerprint = _plan_fingerprint(config, stages)
    tc.manual_seed(config.seed)
    model = StudentNet(config.n_in, config.policy_dim, config.width, config.depth).to(device.torch_device)
    opt = tc.optim.AdamW(model.parameters(), lr=config.lr, weight_decay=config.weight_decay)
    ckpt_path = None if ckpt_dir is None else Path(ckpt_dir) / CHECKPOINT_NAME
    history: List[Dict[str, Any]] = []
    start = 0
    resumed_from: Optional[int] = None
    if ckpt_path is not None and ckpt_path.exists():
        meta = load_checkpoint(ckpt_path, device, model, opt)
        if meta["fingerprint"] != fingerprint:
            raise ValueError("チェックポイントの設定・段階計画が今回と一致しません")
        start = int(meta["epochs_done"])
        history = list(meta["history"])
        resumed_from = start
    end = total if max_epochs_this_run is None else min(total, start + max_epochs_this_run)
    for epoch in range(start, end):
        stage_name, shards = plan[epoch]
        rng = np.random.default_rng([config.seed, epoch])
        sums = {"total": 0.0, "policy_kl": 0.0, "value_teacher": 0.0, "value_result": 0.0, "uncertainty": 0.0}
        count = 0
        model.train()
        shard_order = rng.permutation(len(shards))
        for si in shard_order:
            arrays = read_student_shard(shards[si])
            rows = arrays["x"].shape[0]
            for idx in _batches(rows, batch_size, rng):
                batch = {
                    "pi": tc.as_tensor(arrays["pi"][idx], device=device.torch_device),
                    "v": tc.as_tensor(arrays["v"][idx], device=device.torch_device),
                    "result": tc.as_tensor(arrays["result"][idx], device=device.torch_device),
                    "weight": tc.as_tensor(arrays["weight"][idx], device=device.torch_device),
                    "unc": tc.as_tensor(arrays["unc"][idx], device=device.torch_device),
                }
                x = tc.as_tensor(arrays["x"][idx], device=device.torch_device)
                with _autocast(tc, device):
                    logits, value, unc = model(x)
                terms = distill_loss(logits.float(), value.float(), unc.float(), batch, config)
                opt.zero_grad()
                terms["total"].backward()
                tc.nn.utils.clip_grad_norm_(model.parameters(), config.grad_clip)
                opt.step()
                n = int(idx.shape[0])
                count += n
                for key in sums:
                    sums[key] += float(terms[key].item()) * n
        record = {"epoch": epoch, "stage": stage_name, "rows": count, **{k: (v / max(count, 1)) for k, v in sums.items()}}
        history.append(record)
        if ckpt_path is not None:
            save_checkpoint(
                ckpt_path,
                device,
                model,
                opt,
                {"fingerprint": fingerprint, "epochs_done": epoch + 1, "history": history, "config": config.to_dict()},
            )
    return {
        "device": device.describe(),
        "config": config.to_dict(),
        "total_epochs": total,
        "epochs_done": end,
        "completed": end == total,
        "resumed_from": resumed_from,
        "history": history,
        "params_digest": params_digest(model),
        "batch_size": batch_size,
        "amp": device.name == "gpu",
        "model": model,
        "fingerprint": fingerprint,
    }


__all__ = ["DistillConfig", "DistillStage", "distill_loss", "train_student", "evaluate_kl", "CHECKPOINT_NAME"]
