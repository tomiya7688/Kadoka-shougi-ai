"""ヒヒル（Issue #402）の比較実験と長距離課題集。

同じ教師データ・同じ順序で、局所/全体の切り分け・位置符号・文脈の与え方を比べる。
教師データ（#397-#401 の dataset snapshot）と学習実行（#428）は接続部分で、ここではテンソルを受け取る。
"""

from __future__ import annotations

from dataclasses import replace
from pathlib import Path
from typing import Any, Callable, Dict

import torch

from learning_core.hybrid_models import CONTEXTS, POSITIONS, HybridSpec, build_hybrid, count_parameters

SUITE_PATH = Path(__file__).with_name("long_range_suite.tsv")


# {
#   "責務": {"matched_ablation_specs": "融合モデルに重みの総数が近い CNN のみ・Attention のみの設定を作る"},
#   "処理": ["ブロック数または層数を 1 と 2 にしたときの重み数から、1 増えるごとの差を求める", "融合の重み数に最も近い整数のブロック数・層数を選ぶ"],
#   "引数": {"spec": "融合の HybridSpec"},
#   "戻り値": {"specs": "{'hybrid', 'cnn_only', 'attention_only'} の HybridSpec"},
#   "補足": ["cnn_only は global_token の文脈値を使えないため、文脈値がある場合は 3 条件とも broadcast にする"]
# }
def matched_ablation_specs(spec: HybridSpec) -> Dict[str, HybridSpec]:
    base = replace(spec, mode="hybrid")
    if base.context == "global_token" and base.context_dim > 0:
        base = replace(base, context="broadcast")
    target = count_parameters(build_hybrid(base))
    specs = {"hybrid": base}
    for mode, axis in (("cnn_only", "cnn_blocks"), ("attention_only", "attn_layers")):
        one = count_parameters(build_hybrid(replace(base, mode=mode, **{axis: 1})))
        two = count_parameters(build_hybrid(replace(base, mode=mode, **{axis: 2})))
        specs[mode] = replace(base, mode=mode, **{axis: max(1, 1 + round((target - one) / (two - one)))})
    return specs


# {
#   "責務": {"positional_variants": "位置符号だけが違う設定を作る"},
#   "処理": ["位置符号の全種類で spec を置き換える"],
#   "引数": {"spec": "基準の HybridSpec"},
#   "戻り値": {"specs": "名前から HybridSpec への辞書"}
# }
def positional_variants(spec: HybridSpec) -> Dict[str, HybridSpec]:
    return {pos: replace(spec, pos=pos) for pos in POSITIONS}


# {
#   "責務": {"context_variants": "文脈の与え方だけが違う設定を作る"},
#   "処理": ["none（対照）・broadcast・global_token で spec を置き換える"],
#   "引数": {"spec": "context_dim が正で mode が hybrid か attention_only の HybridSpec"},
#   "戻り値": {"specs": "名前から HybridSpec への辞書"}
# }
def context_variants(spec: HybridSpec) -> Dict[str, HybridSpec]:
    return {context: replace(spec, context=context) for context in CONTEXTS}


# {
#   "責務": {"compare_variants": "各設定を同じデータ・同じ順序で学習し、未学習データの損失と一致率を比べる"},
#   "処理": ["設定ごとに seed を固定してモデルを作る", "seed で決めた同じ順序のミニバッチで方策と WDL を学習する", "評価データで損失と方策一致率を測る"],
#   "引数": {"specs": "名前から HybridSpec への辞書", "train": "(x, policy_index, wdl_index)", "held_out": "(x, policy_index, wdl_index)", "epochs": "周回数", "batch_size": "ミニバッチの大きさ", "lr": "学習率", "seed": "乱数の種", "device": "学習に使う装置"},
#   "戻り値": {"report": "名前から {parameters, loss, policy_accuracy} への辞書"},
#   "補足": ["lr の初期値 1e-3 は Issue #402 の実測で調整する初期値"]
# }
def compare_variants(specs: Dict[str, HybridSpec], train: tuple, held_out: tuple, epochs: int = 1,
                     batch_size: int = 32, lr: float = 1e-3, seed: int = 0, device: str = "cpu") -> Dict[str, dict]:
    loss_fn = torch.nn.functional.cross_entropy
    report = {}
    for name, spec in specs.items():
        torch.manual_seed(seed)
        model = build_hybrid(spec).to(device).train()
        optimizer = torch.optim.AdamW(model.parameters(), lr=lr)
        order = torch.Generator().manual_seed(seed)
        for _ in range(epochs):
            for batch in torch.randperm(len(train[0]), generator=order).split(batch_size):
                x, policy, wdl = (t[batch].to(device) for t in train)
                logits, wdl_logits = model.forward_wdl(x)
                optimizer.zero_grad()
                (loss_fn(logits, policy) + loss_fn(wdl_logits, wdl)).backward()
                optimizer.step()
        model.eval()
        with torch.no_grad():
            x, policy, wdl = (t.to(device) for t in held_out)
            logits, wdl_logits = model.forward_wdl(x)
            report[name] = {
                "parameters": count_parameters(model),
                "loss": float(loss_fn(logits, policy) + loss_fn(wdl_logits, wdl)),
                "policy_accuracy": float((logits.argmax(dim=1) == policy).float().mean()),
            }
    return report


# {
#   "責務": {"load_long_range_suite": "長距離課題集を読む"},
#   "処理": ["コメント行と空行を除き、タブで分ける"],
#   "引数": {"path": "TSV のパス"},
#   "戻り値": {"items": "{id, category, sfen, expected（手の集合）} のリスト"}
# }
def load_long_range_suite(path: Path = SUITE_PATH) -> list:
    items = []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        key, category, sfen, expected = line.split("\t")
        items.append({"id": key, "category": category, "sfen": sfen, "expected": set(expected.split())})
    return items


# {
#   "責務": {"run_long_range_suite": "指し手選択器を課題集で採点する"},
#   "処理": ["各局面の SFEN を選択器に渡す", "返った USI の手が期待手なら正解にする", "分類ごとと全体の正解率を出す"],
#   "引数": {"choose": "SFEN を受け取り USI の指し手（無ければ None）を返す関数。合法手の生成は呼び出し側（#217 Core）の接続部分"},
#   "戻り値": {"report": "{total, categories（分類名から正解率）}"}
# }
def run_long_range_suite(choose: Callable[[str], Any], items: list | None = None) -> dict:
    items = load_long_range_suite() if items is None else items
    results: Dict[str, list] = {}
    for item in items:
        results.setdefault(item["category"], []).append(choose(item["sfen"]) in item["expected"])
    flat = [ok for values in results.values() for ok in values]
    return {
        "total": sum(flat) / len(flat) if flat else 0.0,
        "categories": {name: sum(values) / len(values) for name, values in results.items()},
    }


# {
#   "責務": {"suite_delta": "融合と CNN のみの課題集の差を分類ごとに出す"},
#   "処理": ["同じ分類の正解率を引く"],
#   "引数": {"hybrid": "run_long_range_suite の結果", "cnn_only": "同じ課題集の CNN のみの結果"},
#   "戻り値": {"delta": "{total, categories}。正なら融合が上回る"}
# }
def suite_delta(hybrid: dict, cnn_only: dict) -> dict:
    return {
        "total": hybrid["total"] - cnn_only["total"],
        "categories": {k: v - cnn_only["categories"][k] for k, v in hybrid["categories"].items()},
    }
