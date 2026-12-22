"""World Model の unroll 学習（MuZero 型の損失と Adam による最適化）。

損失は各時刻の方策（交差エントロピー）・価値（二乗誤差）と、各手の報酬（二乗誤差）の和。
dynamics から representation への勾配は1手ごとに 0.5 倍にする。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Dict, List

import torch
from torch.nn import functional as F

from dataset import WindowTensors
from world_model import WorldModel, scale_gradient

GRADIENT_SCALE = 0.5  # 1手ごとの勾配倍率（MuZero の既定）


# {
#   "責務": {"TrainConfig": "学習の設定（unroll長・エポック・バッチ・学習率・seed）を保持する"},
#   "フィールド": {
#     "unroll": "窓の unroll 長 K（1以上）。既定は計画器の standard_settings().max_horizon と同じ5",
#     "epochs": "エポック数（1以上）",
#     "batch_size": "バッチの窓数（1以上）",
#     "learning_rate": "Adam の学習率（正の有限値）",
#     "seed": "重みの初期化とシャッフルの seed"
#   },
#   "補足": {"初期値": "epochs 20・batch 32・学習率 1e-3・seed 0 は仮の値。リーグ結果で調整する（#301 段階2項目3）"}
# }
@dataclass(frozen=True)
class TrainConfig:
    unroll: int = 5
    epochs: int = 20
    batch_size: int = 32
    learning_rate: float = 1e-3
    seed: int = 0

    # {
    #   "責務": {"__post_init__": "設定の範囲を検査する"},
    #   "処理": ["1: 整数の範囲を見る", "2: 学習率が正の有限値かを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"ValueError": "範囲外の値"}
    # }
    def __post_init__(self) -> None:
        for name in ("unroll", "epochs", "batch_size"):
            if getattr(self, name) < 1:
                raise ValueError(f"{name} は1以上にしてください")
        if not (self.learning_rate > 0.0) or self.learning_rate == float("inf"):
            raise ValueError("learning_rate は正の有限値にしてください")


# {
#   "責務": {"unroll_loss": "バッチの窓について unroll 損失の各項を計算する"},
#   "処理": [
#     "1: 観測から潜在を作る",
#     "2: 時刻 k ごとに方策・価値の損失を取る",
#     "3: k が K 未満なら着手で dynamics を回し、報酬の損失を取る",
#     "4: 次の潜在の勾配を 0.5 倍にして次の時刻へ渡す"
#   ],
#   "引数": {"model": "学習対象の WorldModel", "batch": "WindowTensors の部分集合（同じ K）"},
#   "戻り値": {"parts": "policy・value・reward の損失（テンソル）と合計 total"}
# }
def unroll_loss(model: WorldModel, batch: WindowTensors) -> Dict[str, torch.Tensor]:
    unroll = batch.actions.shape[1]
    latent = model.represent(batch.obs)
    policy_loss = torch.zeros((), device=batch.obs.device)
    value_loss = torch.zeros((), device=batch.obs.device)
    reward_loss = torch.zeros((), device=batch.obs.device)
    for step in range(unroll + 1):
        logits, value = model.predict(latent)
        log_probs = F.log_softmax(logits, dim=1)
        policy_loss = policy_loss - (batch.policy[:, step] * log_probs).sum(dim=1).mean()
        value_loss = value_loss + F.mse_loss(value, batch.value[:, step])
        if step < unroll:
            latent, reward = model.dynamics(latent, batch.actions[:, step])
            reward_loss = reward_loss + F.mse_loss(reward, batch.rewards[:, step])
            latent = scale_gradient(latent, GRADIENT_SCALE)
    total = policy_loss + value_loss + reward_loss
    return {"policy": policy_loss, "value": value_loss, "reward": reward_loss, "total": total}


# {
#   "責務": {"train": "窓を Adam で学習し、エポックごとの損失の平均を返す"},
#   "処理": [
#     "1: seed を設定し、Adam を作る",
#     "2: エポックごとに seed から決めた順で窓を並べ、バッチに分けて更新する",
#     "3: 各エポックの損失の平均を履歴に積む"
#   ],
#   "引数": {"model": "学習対象の WorldModel", "windows": "学習データ（K は config.unroll と一致）", "config": "学習の設定", "device": "torch.device"},
#   "戻り値": {"history": "エポックごとの {policy, value, reward, total} の平均値の列"},
#   "副作用": ["model の重みを更新する", "torch の乱数 seed を設定する"],
#   "エラー": {"ValueError": "窓の unroll 長が config.unroll と違う"}
# }
def train(model: WorldModel, windows: WindowTensors, config: TrainConfig, device: Any) -> List[Dict[str, float]]:
    if windows.actions.shape[1] != config.unroll:
        raise ValueError(f"窓の unroll 長 {windows.actions.shape[1]} が設定の {config.unroll} と違います")
    torch.manual_seed(config.seed)
    generator = torch.Generator().manual_seed(config.seed)
    model.to(device)
    model.train()
    optimizer = torch.optim.Adam(model.parameters(), lr=config.learning_rate)
    data = WindowTensors(*(tensor.to(device) for tensor in (
        windows.obs, windows.actions, windows.rewards, windows.policy, windows.value)))
    count = len(data)
    history: List[Dict[str, float]] = []
    for _ in range(config.epochs):
        order = torch.randperm(count, generator=generator).to(device)
        sums = {"policy": 0.0, "value": 0.0, "reward": 0.0, "total": 0.0}
        batches = 0
        for start in range(0, count, config.batch_size):
            index = order[start:start + config.batch_size]
            batch = WindowTensors(*(tensor[index] for tensor in (
                data.obs, data.actions, data.rewards, data.policy, data.value)))
            parts = unroll_loss(model, batch)
            optimizer.zero_grad()
            parts["total"].backward()
            optimizer.step()
            for name in sums:
                sums[name] += float(parts[name].detach())
            batches += 1
        history.append({name: value / batches for name, value in sums.items()})
    return history
