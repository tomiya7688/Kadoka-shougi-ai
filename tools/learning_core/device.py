"""デバイス選択。CUDA が使えれば GPU（torch.cuda）、無ければ CPU で動かす。"""

from __future__ import annotations

import os
from dataclasses import dataclass
from typing import Any, Callable, Optional

DEVICE_ENV = "KADOKA_DEVICE"
VALID_REQUESTS = ("auto", "cpu", "gpu")


# {
#   "責務": {"Device": "選択結果（要求・実際の名前・torch・torch.device・フォールバック理由）を保持する"},
#   "フィールド": {
#     "requested": "要求された値（auto / cpu / gpu）",
#     "name": "実際に使うデバイス名（cpu か gpu）",
#     "torch": "torch モジュール",
#     "torch_device": "torch.device",
#     "fallback_reason": "gpu を使えなかった時の理由。それ以外は空文字"
#   }
# }
@dataclass(frozen=True)
class Device:
    requested: str
    name: str
    torch: Any
    torch_device: Any
    fallback_reason: str = ""

    # {
    #   "責務": {"describe": "結果 JSON に載せる選択記録を返す"},
    #   "処理": ["要求・実際の名前・理由・GPU 名を辞書にする"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def describe(self) -> dict:
        record = {
            "requested": self.requested,
            "name": self.name,
            "fallback_reason": self.fallback_reason,
            "torch_version": self.torch.__version__,
        }
        if self.name == "gpu":
            record["gpu_name"] = self.torch.cuda.get_device_name(self.torch_device)
        return record


# {
#   "責務": {"load_torch": "torch を読み込んで返す"},
#   "処理": ["torch を import する", "失敗したら導入スクリプトを案内する例外にする"],
#   "引数": {},
#   "戻り値": {"torch": "torch モジュール"},
#   "エラー": {"RuntimeError": "torch が導入されていない"}
# }
def load_torch() -> Any:
    try:
        import torch
    except ImportError as error:
        raise RuntimeError(
            "torch が導入されていません。tools/learning_core/install_backend.sh を実行してください"
        ) from error
    return torch


# {
#   "責務": {"resolve_device": "要求（引数・環境変数）からデバイスを決める"},
#   "処理": [
#     "requested が None なら環境変数 KADOKA_DEVICE、それも無ければ auto を使う",
#     "cpu なら CPU を返す",
#     "auto と gpu は torch.cuda.is_available() が真なら cuda を返す",
#     "使えなければ CPU に落とし、理由を fallback_reason に残す"
#   ],
#   "引数": {
#     "requested": "auto / cpu / gpu / None",
#     "environ": "環境変数の辞書。None なら os.environ",
#     "torch_loader": "torch を返す関数。テストで差し替える"
#   },
#   "戻り値": {"device": "Device"},
#   "エラー": {"ValueError": "requested が auto / cpu / gpu のどれでもない", "RuntimeError": "torch が無い"},
#   "補足": ["gpu を明示しても使えなければ CPU へ落とす。落とした事実は fallback_reason で追える"]
# }
def resolve_device(
    requested: Optional[str] = None,
    environ: Optional[dict] = None,
    torch_loader: Callable[[], Any] = load_torch,
) -> Device:
    env = os.environ if environ is None else environ
    value = (requested or env.get(DEVICE_ENV) or "auto").strip().lower()
    if value not in VALID_REQUESTS:
        raise ValueError(f"デバイス指定は {VALID_REQUESTS} のどれかです: {value}")
    torch = torch_loader()
    cpu = Device(value, "cpu", torch, torch.device("cpu"))
    if value == "cpu":
        return cpu
    if torch.cuda.is_available():
        return Device(value, "gpu", torch, torch.device("cuda"))
    return Device(value, "cpu", torch, torch.device("cpu"), "CUDA が使えません")
