"""Deployable Student: DEPLOY_VISIBLE の入力だけから方策・価値・不確実性を出す生徒（Issue #316）。

モデルの胴体と方策・価値ヘッドは tools/learning_core の ResidualMLPPV を使い、その隠れ表現の上に
不確実性ヘッドを載せます。生徒は DeployInput だけを受けるため、特権は型で遮断されます。
"""

from __future__ import annotations

import sys
from pathlib import Path
from typing import Tuple

import numpy as np
import torch
from torch import nn

_TOOLS = Path(__file__).resolve().parents[1]
if str(_TOOLS) not in sys.path:
    sys.path.insert(0, str(_TOOLS))

from learning_core.models import ModelSpec, build_model  # noqa: E402

from .firewall import DeployInput, Schema, StudentOutput  # noqa: E402


# {
#   "責務": {"StudentNet": "生徒のモデル。方策 logits・価値・不確実性を返す（Deployable Student）"},
#   "処理": ["learning_core の残差 MLP の入力層・残差ブロック・方策・価値を借り、隠れ表現に不確実性ヘッドを足す"],
#   "引数": {"n_in": "入力の次元", "policy_dim": "方策の次元", "width": "幅の係数", "depth": "残差ブロック数"},
#   "戻り値": {},
#   "フィールド": {"inp": "入力層", "blocks": "残差ブロック", "policy": "方策ヘッド", "value": "価値ヘッド", "unc": "不確実性ヘッド（0 以上）"},
#   "補足": {"kind": "learning_core の residual_mlp に固定（隠れ表現へ届くため）"}
# }
class StudentNet(nn.Module):
    def __init__(self, n_in: int, policy_dim: int, width: int = 8, depth: int = 1) -> None:
        super().__init__()
        if n_in < 1 or policy_dim < 1:
            raise ValueError("入力と方策の次元は 1 以上です")
        base = build_model(ModelSpec("residual_mlp", (1, 1, n_in), policy_dim, width=width, depth=depth))
        self.inp = base.inp
        self.blocks = base.blocks
        self.policy = base.policy
        self.value = base.value
        self.unc = nn.Sequential(nn.Linear(width * 4, 1), nn.Softplus())

    # {
    #   "責務": {"forward": "方策 logits・価値・不確実性を返す"},
    #   "処理": ["入力層と残差ブロックで隠れ表現を作る", "3 つのヘッドに通す"],
    #   "引数": {"x": "(N, n_in) の入力"},
    #   "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)", "uncertainty": "(N,) 0 以上"}
    # }
    def forward(self, x: torch.Tensor) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
        h = self.inp(x)
        for block in self.blocks:
            h = h + block(h)
        return self.policy(h), self.value(h)[:, 0], self.unc(h)[:, 0]


# {
#   "責務": {"student_fn": "学習済みモデルを DeployInput を受ける生徒関数にする"},
#   "処理": ["評価モードで DeployInput のベクトルを流し、方策の確率・エントロピーを計算する"],
#   "引数": {"model": "StudentNet", "device": "計算に使う装置（省略時は CPU）"},
#   "戻り値": {"fn": "DeployInput を受け StudentOutput を返す関数"}
# }
def student_fn(model: StudentNet, device: torch.device | None = None):
    dev = device or torch.device("cpu")

    # {
    #   "責務": {"fn": "DeployInput を受け、学習済みモデルの出力を返す"},
    #   "処理": ["評価モードで順伝播し、方策の確率・価値・不確実性・エントロピーを返す"],
    #   "引数": {"deploy_input": "生徒入力"},
    #   "戻り値": {"output": "StudentOutput"}
    # }
    def fn(deploy_input: DeployInput) -> StudentOutput:
        model.eval()
        with torch.no_grad():
            x = torch.as_tensor(deploy_input.vector, dtype=torch.float32, device=dev).reshape(1, -1)
            logits, value, unc = model(x)
            probs = torch.softmax(logits[0], dim=0).cpu().numpy().astype(np.float64)
        entropy = float(-(probs * np.log(np.clip(probs, 1e-12, None))).sum())
        return StudentOutput(
            policy=probs,
            value=float(np.clip(value[0].item(), -1.0, 1.0)),
            uncertainty=float(unc[0].item()),
            entropy=entropy,
        )

    return fn


# {
#   "責務": {"input_dim": "schema の生徒項目を並べたときの入力次元を、例となる観測値から求める"},
#   "処理": ["DeployInput を作り、連結ベクトルの長さを返す"],
#   "引数": {"schema": "schema", "example": "生徒項目を全て含む観測値"},
#   "戻り値": {"dim": "入力次元"}
# }
def input_dim(schema: Schema, example: dict) -> int:
    return int(DeployInput.from_mapping(schema, example).vector.shape[0])


__all__ = ["StudentNet", "student_fn", "input_dim"]
