"""泉のクリスタルスライムのチェックポイントと系譜（manifest）の保存・読込。

保存先は weights.pt と manifest.json の 2 つ。読込時に特徴量・行動符号化・構成・重みのハッシュを検査し、
一致しない場合は ValueError にする（既定値で読み替えない）。
"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
from typing import Any, Dict, Optional, Tuple

import torch
from torch import nn

from .action import ACTION_SCHEMA, POLICY_DIM
from .features import FEATURE_SCHEMA, IN_CHANNELS
from .model import CrystalNet, build_model

WEIGHTS_NAME = "weights.pt"
MANIFEST_NAME = "manifest.json"


# {
#   "責務": {"weights_digest": "モデルの重みの SHA-256 を作る（系譜の照合用）"},
#   "処理": ["state_dict の名前と float32 のバイト列を順に SHA-256 へ入れる"],
#   "引数": {"model": "対象のモデル"},
#   "戻り値": {"digest": "16 進の SHA-256"}
# }
def weights_digest(model: nn.Module) -> str:
    h = hashlib.sha256()
    for name, tensor in model.state_dict().items():
        h.update(name.encode("utf-8"))
        h.update(tensor.detach().cpu().numpy().tobytes())
    return h.hexdigest()


# {
#   "責務": {"save_checkpoint": "重みと系譜（manifest）を保存する"},
#   "処理": [
#     "保存先を作り、重みを weights.pt に書く",
#     "特徴量・行動符号化・構成・重みのハッシュ・学習の記録（混合の記録を含む）を manifest.json に書く"
#   ],
#   "引数": {
#     "model": "保存する CrystalNet",
#     "model_id": "モデルの名前",
#     "config": "学習設定の辞書",
#     "dataset_sha256": "学習データの SHA-256",
#     "history": "エポックごとの損失",
#     "out_dir": "保存先",
#     "mixture": "混合の記録の辞書（省略時は null）"
#   },
#   "戻り値": {"manifest": "保存した manifest の辞書"}
# }
def save_checkpoint(
    model: CrystalNet,
    *,
    model_id: str,
    config: Dict[str, Any],
    dataset_sha256: str,
    history: list,
    out_dir: Path,
    mixture: Optional[Dict[str, Any]] = None,
) -> Dict[str, Any]:
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    torch.save(model.state_dict(), out / WEIGHTS_NAME)
    manifest: Dict[str, Any] = {
        "model_id": model_id,
        "feature_schema": FEATURE_SCHEMA,
        "action_schema": ACTION_SCHEMA,
        "in_channels": IN_CHANNELS,
        "policy_dim": POLICY_DIM,
        "width": model.width,
        "depth": model.depth,
        "weights_sha256": weights_digest(model),
        "training": {"config": config, "dataset_sha256": dataset_sha256, "history": history, "mixture": mixture},
    }
    (out / MANIFEST_NAME).write_text(json.dumps(manifest, ensure_ascii=False, indent=2, sort_keys=True), encoding="utf-8")
    return manifest


# {
#   "責務": {"load_checkpoint": "manifest と重みを読み、現在の版と一致することを確かめてモデルを返す"},
#   "処理": [
#     "特徴量・行動符号化・入力の大きさ・方策の次元が現在の版と一致するか確かめる",
#     "幅と深さでモデルを作り、重みを読み込む",
#     "重みのハッシュが manifest と一致するか確かめる",
#     "推論用に eval 状態にする"
#   ],
#   "引数": {"ckpt_dir": "保存先のディレクトリ"},
#   "戻り値": {"model": "CrystalNet", "manifest": "manifest の辞書"}
# }
def load_checkpoint(ckpt_dir: Path) -> Tuple[CrystalNet, Dict[str, Any]]:
    root = Path(ckpt_dir)
    manifest = json.loads((root / MANIFEST_NAME).read_text(encoding="utf-8"))
    if manifest.get("feature_schema") != FEATURE_SCHEMA:
        raise ValueError(f"特徴量の版が一致しません: {manifest.get('feature_schema')!r}")
    if manifest.get("action_schema") != ACTION_SCHEMA:
        raise ValueError(f"行動符号化の版が一致しません: {manifest.get('action_schema')!r}")
    if manifest.get("in_channels") != IN_CHANNELS or manifest.get("policy_dim") != POLICY_DIM:
        raise ValueError("入力の大きさまたは方策の次元が一致しません")
    model = build_model(int(manifest["width"]), int(manifest["depth"]))
    state = torch.load(root / WEIGHTS_NAME, map_location="cpu", weights_only=True)
    model.load_state_dict(state)
    if weights_digest(model) != manifest["weights_sha256"]:
        raise ValueError("重みのハッシュが manifest と一致しません")
    model.eval()
    return model, manifest
