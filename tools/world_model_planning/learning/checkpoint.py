"""World Model のチェックポイント保存と読込（torch.save の辞書）。

辞書のキーは format（world_model_learning_v1）、spec（WorldModelSpec の辞書）、state_dict。
"""

from __future__ import annotations

from typing import Any

import torch

from world_model import WorldModel, build_model

FORMAT = "world_model_learning_v1"


# {
#   "責務": {"save_checkpoint": "学習済みモデルの仕様と重みを1ファイルに保存する"},
#   "処理": ["1: 重みを CPU に移した state_dict を作る", "2: format・spec・state_dict の辞書を torch.save で書く"],
#   "引数": {"path": "保存先のパス", "model": "保存する WorldModel"},
#   "戻り値": {},
#   "副作用": ["path にファイルを書く"]
# }
def save_checkpoint(path: str, model: WorldModel) -> None:
    state = {name: tensor.detach().cpu() for name, tensor in model.state_dict().items()}
    torch.save({"format": FORMAT, "spec": model.spec.to_dict(), "state_dict": state}, path)


# {
#   "責務": {"load_checkpoint": "保存したチェックポイントから WorldModel を作り直す"},
#   "処理": ["1: weights_only で辞書を読む", "2: format を確かめる", "3: spec からモデルを作り、重みを読み込む"],
#   "引数": {"path": "チェックポイントのパス", "device": "torch.device（モデルを置く先）"},
#   "戻り値": {"model": "重みを読み込んだ評価用の WorldModel（eval 済み）"},
#   "エラー": {"ValueError": "format が違う", "RuntimeError": "重みの形が spec と合わない"}
# }
def load_checkpoint(path: str, device: Any) -> WorldModel:
    payload = torch.load(path, map_location="cpu", weights_only=True)
    if payload.get("format") != FORMAT:
        raise ValueError(f"チェックポイントの format が {FORMAT} ではありません")
    model = build_model(payload["spec"])
    model.load_state_dict(payload["state_dict"])
    model.to(device)
    model.eval()
    return model
