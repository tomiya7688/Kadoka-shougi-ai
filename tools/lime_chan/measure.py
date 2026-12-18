#!/usr/bin/env python3
"""Core と USI 対局で、失敗の採掘、保持集合の測定、League の A/B を 1 回行い、昇格の判定の入力を書き出す CLI（Issue #310）。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

from core_adapter import CoreAdapter
from gate import promotion_decision
from pipeline import (
    DEEP_DEPTH,
    PROBE_NODES,
    SHALLOW_DEPTH,
    EngineSetting,
    PipelineError,
    ab_from_summary,
    build_match_config,
    failure_rate,
    league_win_rate,
    mine_failures,
    random_positions,
    run_match,
    set_results,
    train_not_connected,
)
from schema import to_dict
from manifest import DEFAULT_SETTINGS

# 開始局面（平手）。
START_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
# 未見の相手は、候補と基準のどちらの学習にも使わない別の評価関数の設定にする。
UNSEEN_OPPONENT = EngineSetting(name="unseen_material_only", depth=2, spec="material=1")


# {
#   "責務": {"parse_args": "測定 CLI の引数を読む"},
#   "戻り値": {"args": "argparse の結果"}
# }
def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="ライムちゃんの 1 回の測定（Issue #310）")
    parser.add_argument("--core", required=True, help="lime_core_cli の実行ファイル")
    parser.add_argument("--engine", required=True, help="kadoka_usi_engine の実行ファイル")
    parser.add_argument("--usi-match", required=True, help="tools/usi_match/usi_match.py")
    parser.add_argument("--out", required=True, help="出力先のディレクトリ")
    parser.add_argument("--positions", type=int, default=40, help="乱数で作る局面の数")
    parser.add_argument("--plies", type=int, default=12, help="局面を作るときの手数")
    parser.add_argument("--games", type=int, default=4, help="1 組の対局数")
    parser.add_argument("--nodes", type=int, default=PROBE_NODES, help="1 手あたりのノード上限（両者で同じ）")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--jobs", type=int, default=1)
    return parser.parse_args(argv)


# {
#   "責務": {"measure": "失敗の採掘、5 集合の測定、League の A/B、学習の接続状況を 1 回行い、結果を辞書にする"},
#   "処理": [
#     "乱数の局面から失敗を採掘し、split ごとに保存する",
#     "失敗の集合（training、heldout、regression）は、候補と基準の失敗率から測る（高いほど良い）",
#     "通常の League と未見の相手は、usi_match の対局で測る",
#     "候補と基準の対局を、同一計算量の A/B にする",
#     "学習は接続されていないので、その旨を記録する（値を作らない）",
#     "昇格の判定を行う"
#   ],
#   "引数": {"args": "parse_args の結果"},
#   "戻り値": {"measurement": "測定の辞書（記録、集合ごとの値、A/B、判定、学習の状況）"},
#   "副作用": ["out に records.jsonl と measurement.json を作る", "usi_match を子プロセスで実行する"]
# }
def measure(args: argparse.Namespace) -> dict[str, Any]:
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    candidate = EngineSetting(name=f"depth{DEEP_DEPTH}", depth=DEEP_DEPTH, spec="material=1,king_safety=1")
    baseline = EngineSetting(name=f"depth{SHALLOW_DEPTH}", depth=SHALLOW_DEPTH, spec="material=1,king_safety=1")
    usi_match = Path(args.usi_match)
    with CoreAdapter(args.core) as core:
        positions = random_positions(core, START_SFEN, args.positions, args.plies, args.seed)
        records = mine_failures(core, positions, args.nodes)
        (out / "records.jsonl").write_text(
            "".join(json.dumps(to_dict(record), ensure_ascii=False) + "\n" for record in records), encoding="utf-8"
        )
        by_split = {name: [r for r in records if r.split == name] for name in ("training", "heldout", "regression")}

        candidate_values: dict[str, float | None] = {}
        baseline_values: dict[str, float | None] = {}
        for name, subset in (("training_adversarial", "training"), ("heldout_mutation", "heldout"), ("old_regression", "regression")):
            cand_rate = failure_rate(core, by_split[subset], candidate, args.nodes)
            base_rate = failure_rate(core, by_split[subset], baseline, args.nodes)
            candidate_values[name] = None if cand_rate is None else 1.0 - cand_rate
            baseline_values[name] = None if base_rate is None else 1.0 - base_rate

    head_summary = run_match(
        build_match_config(args.engine, candidate, baseline, args.games, args.nodes, args.seed, args.jobs),
        out / "ab_candidate_vs_baseline",
        usi_match,
    )
    candidate_values["normal_league"] = league_win_rate(head_summary)
    baseline_values["normal_league"] = 0.5

    cand_vs_opp = run_match(
        build_match_config(args.engine, candidate, UNSEEN_OPPONENT, args.games, args.nodes, args.seed + 1, args.jobs),
        out / "unseen_candidate_vs_opponent",
        usi_match,
    )
    base_vs_opp = run_match(
        build_match_config(args.engine, baseline, UNSEEN_OPPONENT, args.games, args.nodes, args.seed + 2, args.jobs),
        out / "unseen_baseline_vs_opponent",
        usi_match,
    )
    candidate_values["unseen_opponent"] = league_win_rate(cand_vs_opp)
    baseline_values["unseen_opponent"] = league_win_rate(base_vs_opp)

    results = set_results(candidate_values, baseline_values)
    ab = ab_from_summary(head_summary, args.nodes)
    decision = promotion_decision(results, ab)

    try:
        train_not_connected({})
        cycle_status = "ran"
        cycle_reason = ""
    except PipelineError as error:
        cycle_status = "not_connected"
        cycle_reason = str(error)

    return {
        "settings": {
            "candidate": candidate.__dict__,
            "baseline": baseline.__dict__,
            "unseen_opponent": UNSEEN_OPPONENT.__dict__,
            "positions": args.positions,
            "plies": args.plies,
            "games_per_pair": args.games,
            "nodes": args.nodes,
            "seed": args.seed,
            "regression_tolerance": DEFAULT_SETTINGS["regression_tolerance"],
            "heldout_min_gain": DEFAULT_SETTINGS["heldout_min_gain"],
        },
        "records": {
            "total": len(records),
            "training": len(by_split["training"]),
            "heldout": len(by_split["heldout"]),
            "regression": len(by_split["regression"]),
        },
        "sets": {"candidate": candidate_values, "baseline": baseline_values},
        "ab": {
            "games": head_summary["games"],
            "candidate_wins": head_summary["a_win"],
            "baseline_wins": head_summary["b_win"],
            "draws": head_summary["draw"],
            "verdict": head_summary.get("verdict"),
        },
        "decision": decision,
        "focused_cycle": {"status": cycle_status, "reason": cycle_reason},
    }


# {
#   "責務": {"main": "測定 CLI を実行し、結果を measurement.json に書いて概要を標準出力へ出す"},
#   "処理": ["引数を読む", "測定する", "measurement.json を書く", "判定と学習の状況を表示する"],
#   "引数": {"argv": "コマンドラインの引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "0"}
# }
def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    measurement = measure(args)
    path = Path(args.out) / "measurement.json"
    path.write_text(json.dumps(measurement, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(measurement["decision"], ensure_ascii=False))
    print(f"focused_cycle={measurement['focused_cycle']['status']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
