"""まだない世界（#301）の学習済み World Model 本体（PyTorch）。

representation（観測→潜在）、dynamics（潜在と着手→次の潜在と報酬）、prediction（潜在→方策と価値）の3部品を持つ。
設計は doc/ai/WORLD_MODEL_LEARNING_V1.md を参照する。
"""

from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any, Tuple

import torch
from torch import nn
from torch.nn import functional as F

# {
#   "責務": {"WorldModelSpec": "World Model の入出力と大きさを表す"},
#   "フィールド": {
#     "obs_dim": "観測ベクトルの次元（1以上）",
#     "action_dim": "着手の種類数（1以上）",
#     "latent_dim": "潜在状態の次元（1以上）",
#     "hidden": "中間層の幅（1以上）"
#   },
#   "補足": {
#     "初期値": "latent_dim 64・hidden 128 は仮の値。リーグ結果で調整する（#301 段階2項目3）"
#   }
# }
@dataclass(frozen=True)
class WorldModelSpec:
    obs_dim: int
    action_dim: int
    latent_dim: int = 64
    hidden: int = 128

    # {
    #   "責務": {"__post_init__": "各次元が1以上の整数か検査する"},
    #   "処理": ["1: 4つのフィールドを順に見る", "2: 整数でない・1未満なら ValueError にする"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"ValueError": "次元が1未満、または整数でない"}
    # }
    def __post_init__(self) -> None:
        for name in ("obs_dim", "action_dim", "latent_dim", "hidden"):
            value = getattr(self, name)
            if not isinstance(value, int) or isinstance(value, bool) or value < 1:
                raise ValueError(f"{name} は1以上の整数にしてください: {value!r}")

    # {
    #   "責務": {"to_dict": "チェックポイント用の辞書にする"},
    #   "処理": ["asdict で4つのフィールドを辞書にする"],
    #   "引数": {},
    #   "戻り値": {"record": "フィールド名から値への辞書"}
    # }
    def to_dict(self) -> dict:
        return asdict(self)


# {
#   "責務": {"WorldModel": "representation・dynamics・prediction を束ねた学習対象のモデル"},
#   "フィールド": {
#     "spec": "入出力と大きさ（WorldModelSpec）",
#     "representation": "観測から潜在を作る MLP",
#     "dynamics_body": "潜在と one-hot 着手から潜在の差分を作る MLP",
#     "reward_head": "潜在と着手から報酬を作る MLP",
#     "prediction_trunk": "潜在から方策と価値の共通中間層を作る MLP",
#     "policy_head": "中間層から方策ロジットを作る線形層",
#     "value_head": "中間層から価値（-1以上1以下）を作る線形層と tanh"
#   },
#   "補足": {
#     "潜在の範囲": "representation と dynamics の出力は tanh で -1 から 1 に収める"
#   }
# }
class WorldModel(nn.Module):
    # {
    #   "責務": {"__init__": "3部品の層を作る"},
    #   "処理": ["1: representation を作る", "2: dynamics の本体と報酬の頭を作る", "3: prediction の中間層と方策・価値の頭を作る"],
    #   "引数": {"spec": "入出力と大きさ"},
    #   "戻り値": {}
    # }
    def __init__(self, spec: WorldModelSpec) -> None:
        super().__init__()
        self.spec = spec
        self.representation = nn.Sequential(
            nn.Linear(spec.obs_dim, spec.hidden),
            nn.ReLU(),
            nn.Linear(spec.hidden, spec.latent_dim),
            nn.Tanh(),
        )
        # 着手を one-hot にして潜在と連結する。出力は潜在の差分
        self.dynamics_body = nn.Sequential(
            nn.Linear(spec.latent_dim + spec.action_dim, spec.hidden),
            nn.ReLU(),
            nn.Linear(spec.hidden, spec.latent_dim),
        )
        self.reward_head = nn.Sequential(
            nn.Linear(spec.latent_dim + spec.action_dim, spec.hidden),
            nn.ReLU(),
            nn.Linear(spec.hidden, 1),
        )
        self.prediction_trunk = nn.Sequential(nn.Linear(spec.latent_dim, spec.hidden), nn.ReLU())
        self.policy_head = nn.Linear(spec.hidden, spec.action_dim)
        self.value_head = nn.Sequential(nn.Linear(spec.hidden, 1), nn.Tanh())

    # {
    #   "責務": {"represent": "観測の行列から潜在の行列を作る（representation）"},
    #   "処理": ["観測を representation に通す"],
    #   "引数": {"obs": "形状 (B, obs_dim) の実数テンソル"},
    #   "戻り値": {"latent": "形状 (B, latent_dim)。各成分は -1 から 1"}
    # }
    def represent(self, obs: torch.Tensor) -> torch.Tensor:
        return self.representation(obs)

    # {
    #   "責務": {"dynamics": "潜在と着手から次の潜在と報酬を作る（dynamics）"},
    #   "処理": ["1: 着手を one-hot にして潜在と連結する", "2: 本体で差分を作り、潜在に足して tanh で収める", "3: 同じ入力から報酬を作る"],
    #   "引数": {"latent": "形状 (B, latent_dim)", "action": "形状 (B,) の着手ID（整数）"},
    #   "戻り値": {"next_latent": "形状 (B, latent_dim)", "reward": "形状 (B,) の報酬"}
    # }
    def dynamics(self, latent: torch.Tensor, action: torch.Tensor) -> Tuple[torch.Tensor, torch.Tensor]:
        onehot = F.one_hot(action, self.spec.action_dim).to(latent.dtype)
        joined = torch.cat([latent, onehot], dim=1)
        next_latent = torch.tanh(latent + self.dynamics_body(joined))
        reward = self.reward_head(joined).squeeze(1)
        return next_latent, reward

    # {
    #   "責務": {"predict": "潜在から方策ロジットと価値を作る（prediction）"},
    #   "処理": ["1: 中間層に通す", "2: 方策ロジットを作る", "3: 価値を作る"],
    #   "引数": {"latent": "形状 (B, latent_dim)"},
    #   "戻り値": {"logits": "形状 (B, action_dim) の方策ロジット", "value": "形状 (B,) の価値（-1 から 1）"}
    # }
    def predict(self, latent: torch.Tensor) -> Tuple[torch.Tensor, torch.Tensor]:
        trunk = self.prediction_trunk(latent)
        logits = self.policy_head(trunk)
        value = self.value_head(trunk).squeeze(1)
        return logits, value

    # {
    #   "責務": {"forward": "観測から方策ロジットと価値を一度に作る（推論の入口）"},
    #   "処理": ["represent で潜在を作り、predict に渡す"],
    #   "引数": {"obs": "形状 (B, obs_dim) の実数テンソル"},
    #   "戻り値": {"result": "(logits, value) の組"}
    # }
    def forward(self, obs: torch.Tensor) -> Tuple[torch.Tensor, torch.Tensor]:
        return self.predict(self.represent(obs))


# {
#   "責務": {"scale_gradient": "順伝播の値を変えず、戻る勾配だけを scale 倍にする"},
#   "処理": ["値は tensor のまま、勾配の経路を detach と混ぜて scale の割合にする"],
#   "引数": {"tensor": "対象の tensor", "scale": "勾配の倍率（0以上1以下）"},
#   "戻り値": {"result": "値が同じで勾配が scale 倍になる tensor"}
# }
def scale_gradient(tensor: torch.Tensor, scale: float) -> torch.Tensor:
    # 値は同じで、勾配だけが scale 倍になる
    return tensor * scale + tensor.detach() * (1.0 - scale)


# {
#   "責務": {"build_model": "辞書の仕様から WorldModel を作る（チェックポイント読込で使う）"},
#   "処理": ["WorldModelSpec を作り、WorldModel を返す"],
#   "引数": {"record": "WorldModelSpec.to_dict の辞書"},
#   "戻り値": {"model": "未学習の WorldModel"},
#   "エラー": {"TypeError": "辞書のキーが WorldModelSpec と合わない"}
# }
def build_model(record: dict[str, Any]) -> WorldModel:
    return WorldModel(WorldModelSpec(**record))
