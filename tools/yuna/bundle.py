"""ユナの生徒モデルの保存と読込（USI エンジンが使う形式）（Issue #316）。

形式は `yuna.bundle.v1`。モデルの重みと、構造を決める次元（n_in・方策の次元・幅・深さ）を 1 つの ファイルに入れます。
"""

from __future__ import annotations

import sys
from pathlib import Path
from typing import Any, Dict

import torch

_TOOLS = Path(__file__).resolve().parents[1]
if str(_TOOLS) not in sys.path:
    sys.path.insert(0, str(_TOOLS))

from privileged_distill.student import StudentNet  # noqa: E402

BUNDLE_FORMAT = "yuna.bundle.v1"


# {
#   "責務": {"save_bundle": "生徒モデルを yuna.bundle.v1 の形式で保存する"},
#   "処理": ["構造の次元と重みを 1 つの辞書にして torch.save する"],
#   "引数": {"path": "保存先", "model": "StudentNet", "n_in": "入力の次元", "policy_dim": "方策の次元", "width": "幅", "depth": "残差ブロック数"},
#   "戻り値": {},
#   "副作用": ["path にファイルを書く"]
# }
def save_bundle(path: Path, model: StudentNet, n_in: int, policy_dim: int, width: int, depth: int) -> None:
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    torch.save(
        {
            "format": BUNDLE_FORMAT,
            "n_in": int(n_in),
            "policy_dim": int(policy_dim),
            "width": int(width),
            "depth": int(depth),
            "state_dict": {k: v.detach().cpu() for k, v in model.state_dict().items()},
        },
        path,
    )


# {
#   "責務": {"load_bundle": "yuna.bundle.v1 を読み、評価モードの StudentNet を返す"},
#   "処理": ["形式名を確かめ、構造を作って重みを読み込む"],
#   "引数": {"path": "bundle のパス"},
#   "戻り値": {"model": "評価モードの StudentNet", "meta": "構造の次元の辞書"},
#   "エラー": {"ValueError": "形式名が違う"}
# }
def load_bundle(path: Path) -> tuple:
    data: Dict[str, Any] = torch.load(path, map_location="cpu", weights_only=True)
    if data.get("format") != BUNDLE_FORMAT:
        raise ValueError(f"bundle の形式が違います: {data.get('format')}")
    model = StudentNet(data["n_in"], data["policy_dim"], data["width"], data["depth"])
    model.load_state_dict(data["state_dict"])
    model.eval()
    meta = {k: data[k] for k in ("n_in", "policy_dim", "width", "depth")}
    return model, meta


__all__ = ["BUNDLE_FORMAT", "save_bundle", "load_bundle"]
