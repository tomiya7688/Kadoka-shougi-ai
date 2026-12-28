"""Crystal Model Dashboard の表示データと静的 HTML（#397）。GUI（#323）への組み込みは未接続。"""

from __future__ import annotations

import html
from typing import Any, Dict, Mapping, Optional, Sequence

SCHEMA = "crystal_dashboard_v1"


# {
#   "責務": {"build_dashboard": "manifest と計測・対局の記録から表示データを作る"},
#   "処理": [
#     "構成・チェックポイント・学習・混合・損失を manifest から取る",
#     "Rating・遅延などの外部の値は与えられた分だけ入れ、無ければ None にする"
#   ],
#   "引数": {
#     "manifest": "save_checkpoint の manifest",
#     "bench": "measure_model の結果（任意）",
#     "ratings": "raw・integrated・full の Rating（任意）",
#     "promotions": "昇格の判定の履歴（任意）"
#   },
#   "戻り値": {"dashboard": "表示データの辞書"}
# }
def build_dashboard(
    manifest: Mapping[str, Any],
    bench: Optional[Mapping[str, Any]] = None,
    ratings: Optional[Mapping[str, float]] = None,
    promotions: Sequence[Mapping[str, Any]] = (),
) -> Dict[str, Any]:
    training = manifest["training"]
    history = training["history"]
    mixture = training.get("mixture")
    bench, ratings = bench or {}, ratings or {}
    return {
        "schema": SCHEMA,
        "model_id": manifest["model_id"],
        "width": manifest["width"],
        "blocks": manifest["depth"],
        "checkpoint": manifest["weights_sha256"],
        "epochs": len(history),
        "dataset_sha256": training["dataset_sha256"],
        "dataset_mixture": mixture,
        "loss": history[-1]["loss"] if history else None,
        "params": bench.get("params"),
        "macs": bench.get("macs"),
        "latency_ms": bench.get("latency_ms"),
        "positions_per_second": bench.get("positions_per_second"),
        "vram_bytes": bench.get("vram_bytes"),
        "ratings": {m: ratings.get(m) for m in ("raw", "integrated", "full")},
        "promotions": list(promotions),
    }


# {
#   "責務": {"render_html": "表示データを静的な HTML の表にする"},
#   "処理": ["各項目を 1 行にし、値をエスケープする。None は未計測と表示する"],
#   "引数": {"dashboard": "build_dashboard の結果"},
#   "戻り値": {"html": "HTML の文字列"}
# }
def render_html(dashboard: Mapping[str, Any]) -> str:
    rows = "".join(
        f"<tr><th>{html.escape(str(k))}</th><td>{html.escape('未計測' if v is None else str(v))}</td></tr>"
        for k, v in dashboard.items()
    )
    return f'<!doctype html><meta charset="utf-8"><title>Crystal Model Dashboard</title><table>{rows}</table>'
