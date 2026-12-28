"""学習率の自動推定。小さな検証分割で短い学習を行い、検証損失が最小の学習率を選ぶ（Issue #66）。"""

from __future__ import annotations

import importlib.util
import math
from pathlib import Path
from typing import Any, Dict, List, Tuple

import numpy as np
import torch

from .models import ModelSpec, build_model

_HEAVY_SLOT_PATH = Path(__file__).resolve().parents[1] / "heavy_job" / "heavy_slot.py"


# {
#   "責務": {"_load_search": "学習ジョブ実行器の学習率探索（格子と黄金分割）を読み込む"},
#   "処理": ["heavy_slot.py をパスから読み込み、探索関数を返す"],
#   "引数": {},
#   "戻り値": {"search": "heavy_slot.search_learning_rate"}
# }
def _load_search() -> Any:
    spec = importlib.util.spec_from_file_location("kadoka_heavy_slot", _HEAVY_SLOT_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.search_learning_rate


# {
#   "責務": {"fit_validation_losses": "指定の設定で短く学習し、エポックごとの検証損失を返す"},
#   "処理": [
#     "seed で固定して行を訓練と検証に分ける",
#     "モデルを作り、AdamW で方策損失と価値損失の重み付き和を最小化する（trainer.py と同じ損失と勾配上限）",
#     "エポックごとに検証分割の方策交差エントロピーと価値二乗誤差の和を記録する（重みに依らない指標）"
#   ],
#   "引数": {
#     "x": "入力 (N, C*H*W)", "pi": "方策目標 (N, policy_dim)", "v": "価値目標 (N,)", "spec": "ModelSpec",
#     "lr": "学習率", "batch_size": "バッチ", "weight_decay": "重み減衰", "value_weight": "価値損失の重み",
#     "epochs": "エポック数", "seed": "初期化・分割・並べ替えの seed", "val_fraction": "検証に使う行の割合"
#   },
#   "戻り値": {"losses": "エポックごとの検証損失。発散した時は inf"},
#   "エラー": {"ValueError": "訓練または検証の行が無い"},
#   "補足": ["CPU で実行する短い試行用で、本番の学習は trainer.py が行う"]
# }
def fit_validation_losses(
    x: np.ndarray, pi: np.ndarray, v: np.ndarray, spec: ModelSpec, *, lr: float, batch_size: int,
    weight_decay: float, value_weight: float, epochs: int, seed: int, val_fraction: float = 0.25,
) -> List[float]:
    rows = x.shape[0]
    val_rows = int(rows * val_fraction)
    if val_rows < 1 or rows - val_rows < 1:
        raise ValueError("訓練と検証の両方に 1 行以上が必要です")
    order = np.random.default_rng([seed, 1]).permutation(rows)
    val_idx, train_idx = order[:val_rows], order[val_rows:]
    tx, tpi, tv = (torch.from_numpy(np.asarray(a, dtype=np.float32)) for a in (x, pi, v))
    torch.manual_seed(seed)
    model = build_model(spec)
    opt = torch.optim.AdamW(model.parameters(), lr=lr, weight_decay=weight_decay)
    rng = np.random.default_rng([seed, 2])
    losses: List[float] = []
    for _ in range(epochs):
        model.train()
        shuffled = rng.permutation(train_idx)
        for start in range(0, len(shuffled), batch_size):
            idx = torch.from_numpy(shuffled[start : start + batch_size])
            logits, value = model(tx[idx])
            policy_loss = -(tpi[idx] * torch.log_softmax(logits, dim=1)).sum(dim=1).mean()
            loss = policy_loss + value_weight * ((value - tv[idx]) ** 2).mean()
            opt.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            opt.step()
        model.eval()
        with torch.no_grad():
            idx = torch.from_numpy(val_idx)
            logits, value = model(tx[idx])
            score = float(-(tpi[idx] * torch.log_softmax(logits, dim=1)).sum(dim=1).mean() + ((value - tv[idx]) ** 2).mean())
        losses.append(score if math.isfinite(score) else math.inf)
    return losses


# {
#   "責務": {"estimate_learning_rate": "手元のデータの一部で学習率を自動推定する"},
#   "処理": [
#     "行が max_rows を超える時は seed で選んで減らす",
#     "対数の範囲 [1e-5, 1e-1] を格子と黄金分割で探し、短い学習の検証損失が最小の学習率を選ぶ"
#   ],
#   "引数": {
#     "x": "入力", "pi": "方策目標", "v": "価値目標", "spec": "ModelSpec", "batch_size": "バッチ",
#     "weight_decay": "重み減衰", "value_weight": "価値損失の重み", "epochs": "1 試行のエポック数（短くする）",
#     "seed": "seed", "max_rows": "試行に使う最大行数"
#   },
#   "戻り値": {"result": "(選んだ学習率, 試行の履歴。各要素は learning_rate と val_loss)"},
#   "エラー": {"ValueError": "行が足りない、またはすべての試行が発散した"}
# }
def estimate_learning_rate(
    x: np.ndarray, pi: np.ndarray, v: np.ndarray, spec: ModelSpec, *, batch_size: int = 256,
    weight_decay: float = 1e-4, value_weight: float = 1.0, epochs: int = 2, seed: int = 0, max_rows: int = 4096,  # 試行の長さと行数は仮の値、Issue #66
) -> Tuple[float, List[Dict[str, float]]]:
    if x.shape[0] > max_rows:
        keep = np.random.default_rng([seed, 3]).choice(x.shape[0], max_rows, replace=False)
        x, pi, v = x[keep], pi[keep], v[keep]

    # {"責務": {"evaluate": "1 つの学習率の試行を行う"}, "処理": ["短い学習の最後の検証損失を返す"], "引数": {"lr": "学習率"}, "戻り値": {"trial": "探索器が読む辞書"}}
    def evaluate(lr: float) -> Dict[str, Any]:
        loss = fit_validation_losses(
            x, pi, v, spec, lr=lr, batch_size=batch_size, weight_decay=weight_decay,
            value_weight=value_weight, epochs=epochs, seed=seed,
        )[-1]
        return {"learning_rate": lr, "exit_code": 0, "val_loss": loss}

    trials, _ = _load_search()(evaluate)
    best = min(trials, key=lambda t: t["val_loss"])
    if not math.isfinite(best["val_loss"]):
        raise ValueError("すべての学習率で発散しました")
    return best["learning_rate"], [{"learning_rate": t["learning_rate"], "val_loss": t["val_loss"]} for t in trials]
