"""Hihiru Attention Dashboard（Issue #402）。集めた値を 1 枚の静的 HTML にする。

GUI（#323）の画面への組み込みは接続部分。注意は「attention diagnostic」と表示し、AI の理由とは扱わない。
"""

from __future__ import annotations

import html
from typing import Any

from learning_core.hybrid_models import HybridSpec

from .benchmark import estimate_macs

UNMEASURED = "未計測"


# {
#   "責務": {"_cell": "値を表示用の文字列にする"},
#   "処理": ["None は未計測にする", "小数は有効 4 桁にする", "HTML をエスケープする"],
#   "引数": {"value": "任意の値"},
#   "戻り値": {"text": "エスケープ済みの文字列"}
# }
def _cell(value: Any) -> str:
    if value is None:
        return UNMEASURED
    return html.escape(f"{value:.4g}" if isinstance(value, float) else str(value))


# {
#   "責務": {"_table": "行の列を HTML の表にする"},
#   "処理": ["各行の先頭を見出し、残りを値にする"],
#   "引数": {"rows": "(見出し, 値, ...) の列"},
#   "戻り値": {"html": "table 要素"}
# }
def _table(rows: list) -> str:
    body = "".join(f"<tr><th>{_cell(r[0])}</th>" + "".join(f"<td>{_cell(v)}</td>" for v in r[1:]) + "</tr>" for r in rows)
    return f"<table border='1'>{body}</table>"


# {
#   "責務": {"render_dashboard": "Dashboard の HTML を作る"},
#   "処理": ["構造と計算量の表を作る", "性能・レーティング・HybridGain・注意の診断・長距離の差・3 条件の比較の表を作る", "attention があれば 1 升からの注意を 9x9 の濃淡で描く"],
#   "引数": {
#     "spec": "HybridSpec",
#     "data": "任意の値の辞書。parameters、benchmark（benchmark の結果）、ratings（段階名から値）、hybrid_gain、average_attention_distance、head_diversity、suite_delta（suite_delta の結果）、comparison（compare_variants の結果）、attention（81 個の重み）、query_square。無い値は未計測"
#   },
#   "戻り値": {"page": "HTML 全体の文字列"},
#   "エラー": {"ValueError": "attention が 81 個でない場合"}
# }
def render_dashboard(spec: HybridSpec, data: dict) -> str:
    bench = data.get("benchmark") or {}
    batches = bench.get("batches", {})
    ratings = data.get("ratings") or {}
    delta = data.get("suite_delta") or {}
    parts = [
        "<!doctype html><meta charset='utf-8'><title>Hihiru Attention Dashboard</title><h1>Hihiru Attention Dashboard</h1>",
        _table([("CNN blocks", spec.cnn_blocks), ("CNN channels", spec.cnn_channels), ("token dim", spec.dim),
                ("attention blocks", spec.attn_layers), ("heads", spec.heads), ("params", data.get("parameters")),
                ("FLOPs（見積り）", 2 * estimate_macs(spec))]),
        "<h2>latency</h2>",
        _table([(f"batch {k} (ms)", v["latency_ms"]) for k, v in batches.items()] or [("batch 1 (ms)", None)]),
        "<h2>Rating</h2>",
        _table([(name, ratings.get(name.lower())) for name in ("Raw", "Integrated", "Full")]
               + [("HybridGain", data.get("hybrid_gain"))]),
        "<h2>attention diagnostic</h2>",
        _table([("average attention distance", data.get("average_attention_distance")),
                ("head diversity", data.get("head_diversity")),
                ("long-range suite delta", delta.get("total"))] + sorted(delta.get("categories", {}).items())),
        "<h2>CNN-only / Attention-only / Hybrid</h2>",
        _table([("mode", "params", "loss", "policy accuracy")]
               + [(k, v.get("parameters"), v.get("loss"), v.get("policy_accuracy")) for k, v in (data.get("comparison") or {}).items()]),
    ]
    weights = data.get("attention")
    if weights is not None:
        if len(weights) != 81:
            raise ValueError("attention は 81 個の重みである必要があります")
        peak = max(weights) or 1.0
        rows = "".join(
            "<tr>" + "".join(
                f"<td style='width:2em;height:2em;background:rgba(200,0,0,{weights[r * 9 + c] / peak:.3f})'></td>"
                for c in range(9)) + "</tr>" for r in range(9))
        parts.append(f"<h2>attention diagnostic（升 {_cell(data.get('query_square'))} から）</h2><table border='1'>{rows}</table>")
    return "".join(parts)
