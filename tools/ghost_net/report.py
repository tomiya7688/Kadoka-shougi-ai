"""benchmark JSON の matched 比較と Yuyuru Ghost Dashboard（静的 HTML）を作る（Issue #401）。

入力は ghost_net_bench と bench_torch.py の JSON。Lyrical / Propeller は同じ entries 形式の JSON を渡せば比較できる。
"""

from __future__ import annotations

import argparse
import html
import json
from pathlib import Path
from typing import Optional, Sequence

# matched とみなす相対差の上限（仮の値 #401）
DEFAULT_TOLERANCE = 0.1  # 仮の値 #401
COLUMNS = ("name", "params", "macs", "latency_ms", "eval_per_s", "vram_bytes", "raw_rating", "integrated_rating", "full_rating", "ghost_utility")


# {
#   "責務": {"matched_pairs": "相手の各モデルに、指定した量が最も近い自分のモデルを対応づける"},
#   "処理": ["相対差が最小の組を選ぶ", "許容差を超える組は捨てる"],
#   "引数": {"ours": "entries", "theirs": "entries", "key": "params か latency_ms", "tolerance": "相対差の上限"},
#   "戻り値": {"pairs": "ours・theirs・relative_gap の辞書の列"}
# }
def matched_pairs(ours: list, theirs: list, key: str, tolerance: float = DEFAULT_TOLERANCE) -> list:
    pairs = []
    for other in theirs:
        if not ours or other[key] <= 0:
            continue
        best = min(ours, key=lambda e: abs(e[key] - other[key]))
        gap = abs(best[key] - other[key]) / other[key]
        if gap <= tolerance:
            pairs.append({"ours": best["name"], "theirs": other["name"], "relative_gap": gap})
    return pairs


# {
#   "責務": {"_table": "辞書の列を HTML の表にする"},
#   "処理": ["値をエスケープする", "無い値は未測定と表示する"],
#   "引数": {"rows": "辞書の列", "columns": "列名"},
#   "戻り値": {"html": "table 要素"}
# }
def _table(rows: list, columns: Sequence[str]) -> str:
    head = "".join(f"<th>{html.escape(c)}</th>" for c in columns)
    body = "".join(
        "<tr>" + "".join(f"<td>{html.escape('未測定' if r.get(c) is None else str(r[c]))}</td>" for c in columns) + "</tr>"
        for r in rows
    )
    return f"<table border=\"1\"><tr>{head}</tr>{body}</table>"


# {
#   "責務": {"render_dashboard": "Yuyuru Ghost Dashboard の HTML を作る"},
#   "処理": ["モデル一覧の表を作る", "診断（相関・実効ランク・寄与）があれば表にする", "比較対象ごとの matched の組を表にする"],
#   "引数": {"report": "benchmark の JSON（任意の diagnostics を含む）", "others": "比較対象の JSON の列"},
#   "戻り値": {"page": "HTML 文字列"}
# }
def render_dashboard(report: dict, others: Sequence[dict] = ()) -> str:
    parts = ["<!doctype html><meta charset=\"utf-8\"><title>Yuyuru Ghost Dashboard</title>",
             f"<h1>Yuyuru Ghost Dashboard</h1><p>device: {html.escape(str(report.get('device')))}</p>",
             _table(report.get("entries", []), COLUMNS),
             "<pre>Intrinsic features\n   |\n   +--&gt; ghost feature family (depthwise)</pre>"]
    diagnostics = report.get("diagnostics")
    if diagnostics:
        parts.append(f"<p>policy_contribution: {diagnostics['policy_contribution']} / value_contribution: {diagnostics['value_contribution']}</p>")
        parts.append(_table(diagnostics["modules"], ("channel_correlation", "effective_rank", "intrinsic_rms", "ghost_rms", "ablation_sensitivity")))
    for other in others:
        for key in ("params", "latency_ms"):
            parts.append(f"<h2>{html.escape(str(other.get('family')))} matched {key}</h2>")
            parts.append(_table(matched_pairs(report.get("entries", []), other.get("entries", []), key), ("ours", "theirs", "relative_gap")))
    return "".join(parts)


# {
#   "責務": {"main": "JSON を読んで HTML を書き出す"},
#   "処理": ["引数を読む", "render_dashboard の結果を保存する"],
#   "引数": {"argv": "report, --compare, --output"},
#   "戻り値": {"code": "0"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report")
    parser.add_argument("--compare", nargs="*", default=[])
    parser.add_argument("--output", required=True)
    args = parser.parse_args(argv)
    load = lambda p: json.loads(Path(p).read_text(encoding="utf-8"))  # noqa: E731
    Path(args.output).write_text(render_dashboard(load(args.report), [load(p) for p in args.compare]), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
