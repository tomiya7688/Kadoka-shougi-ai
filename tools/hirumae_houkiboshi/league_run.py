#!/usr/bin/env python3
"""真昼のほうき星の AI Pool / League 登録の実行と、実対局による強さの測定（#308）。

次を行う。
- 登録情報（manifest の league.participant）を作る（設定のハッシュは正規化した JSON の SHA-256）。
- 同一計算量（同じ Depth・同じ nodes・同じ評価）の scalar 基準との A/B 対局の設定を作る。
- Pool の対戦相手（学習に使った型・学習に使わない型）との対局の設定を作る。
- usi_match.py を 1 本ずつ順に実行し、結果（勝率・Wilson 区間・遅延・方針の逸脱率）を JSON にまとめる。

対局の並列数は 1 に固定する（共有の 4 コアのため）。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path
from typing import Any, Optional

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
sys.path.insert(0, str(REPO_ROOT / "tools" / "usi_match"))
sys.path.insert(0, str(HERE))

from search_integration import DEFAULT_ANCHOR_SCALE_CP  # noqa: E402
from usi_match import judge, wilson_interval  # noqa: E402

# 同一計算量の条件（A/B と Pool 対局で共通。#308 で実測後に定める）。
DEFAULT_DEPTH = 4  # 初期値。実測で決める（#308）
DEFAULT_NODES = 6000  # 初期値。実測で決める（#308）
DEFAULT_MAX_PLIES = 160  # 初期値。実測で決める（#308）
DEFAULT_EVAL = "material=1,king_safety=1"
DEFAULT_MARGIN_CP = 30  # 初期値。実測で決める（#308）
DEFAULT_SEED = 308  # 初期値。実測で決める（#308）
# Pool の対戦相手。role=training は学習データの対局に近い型、heldout は学習に使っていない評価の型。
POOL_OPPONENTS = {
    "kadoka_d3_mat": {"depth": 3, "eval": "material=1", "role": "training"},
    "kadoka_d2_hang_pawn": {"depth": 2, "eval": "material=1,hanging_piece=1,pawn_advance=1", "role": "heldout"},
    "kadoka_d4_mat_pst": {"depth": 4, "eval": "material=1,piece_square=1", "role": "heldout"},
}
# 対局の方式（腕）。幅・換算尺度・追加探索の割合・リスク係数は #308 の A/B で決める初期値で、採用判定には対局結果で確かめた値だけを使う。
ARMS: dict[str, dict[str, Any]] = {
    "ev": {"policy": "ev", "margin": DEFAULT_MARGIN_CP, "extra": []},
    "rerank": {"policy": "adaptive", "margin": DEFAULT_MARGIN_CP, "extra": []},
    "extra": {"policy": "adaptive", "margin": DEFAULT_MARGIN_CP, "extra": ["--extra-fraction", "0.4", "--extra-topk", "1"]},
    "backup": {"policy": "adaptive", "margin": DEFAULT_MARGIN_CP, "extra": ["--mode", "backup", "--risk-lambda", "0.5"]},
}
ENGINE_PLACEHOLDER = "<KADOKA_USI_ENGINE>"
WRAPPER = "tools/hirumae_houkiboshi/usi_engine.py"


# {
#   "責務": {"config_hash": "設定の辞書を正規化した JSON の SHA-256 を、sha256: 接頭辞つきで返す"},
#   "処理": ["キーを整列し空白を除いた JSON にする", "UTF-8 の SHA-256 を求める"],
#   "引数": {"config": "JSON に変換できる辞書"},
#   "戻り値": {"hash": "sha256:<64 桁の小文字 16 進>"}
# }
def config_hash(config: dict[str, Any]) -> str:
    text = json.dumps(config, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    return "sha256:" + hashlib.sha256(text.encode("utf-8")).hexdigest()


# {
#   "責務": {"participant_record": "AI Pool / League へ登録する個体の記録を作る（ParticipantRegistry の項目に対応）"},
#   "引数": {"model_version": "予測モデルの版", "margin_cp": "採点の幅", "depth": "探索の深さ", "nodes": "go の nodes", "anchor_scale_cp": "期待値を探索の評価値へ合わせる尺度（0 は合わせない）"},
#   "戻り値": {"record": "kind・family・layer・model・設定のハッシュを持つ辞書"}
# }
def participant_record(model_version: str, margin_cp: int, depth: int, nodes: int, anchor_scale_cp: float = DEFAULT_ANCHOR_SCALE_CP) -> dict[str, Any]:
    search = {"engine": "kadoka_usi_engine", "depth": depth, "eval_terms": DEFAULT_EVAL, "candidate_report": True}
    orchestrator = {"wrapper": WRAPPER, "policy": "adaptive", "margin_cp": margin_cp, "anchor_scale_cp": anchor_scale_cp, "model_version": model_version}
    time_control = {"time_control": "per_move", "nodes": nodes}
    return {
        "kind": "experimental",
        "family": "hirumae-houkiboshi",
        "layer": "integrated",
        "model_id": "hirumae-houkiboshi-distvalue",
        "model_version": model_version,
        "search_config_hash": config_hash(search),
        "orchestrator_config_hash": config_hash(orchestrator),
        "time_control_config_hash": config_hash(time_control),
    }


# {
#   "責務": {"hirumae_engine": "真昼のほうき星の対局エンジン指定（usi_match の engines の 1 件）を作る"},
#   "引数": {"name": "表示名", "engine": "kadoka_usi_engine のパス", "margin_cp": "採点の幅", "policy": "方針の指定", "depth": "探索の深さ", "trace": "トレースの出力先（空なら無し）", "anchor_scale_cp": "期待値を探索の評価値へ合わせる尺度（0 は合わせない）", "checkpoint": "使うチェックポイント（空なら manifest の先頭）", "extra": "ラッパーへ渡す追加の引数（--mode など）"},
#   "戻り値": {"spec": "command・args・options を持つ辞書"}
# }
def hirumae_engine(name: str, engine: str, margin_cp: int, policy: str, depth: int, trace: Optional[str], anchor_scale_cp: float = DEFAULT_ANCHOR_SCALE_CP, checkpoint: Optional[str] = None, extra: Optional[list[str]] = None) -> dict[str, Any]:
    options: dict[str, Any] = {"Depth": depth, "EvalTerms": DEFAULT_EVAL}
    if trace:
        options["TraceFile"] = trace
    args = [str(REPO_ROOT / WRAPPER), "--engine", engine, "--margin", str(margin_cp), "--policy", policy, "--anchor-scale", str(anchor_scale_cp)]
    if checkpoint:
        args += ["--checkpoint", checkpoint]
    args += list(extra or [])
    return {
        "name": name,
        "command": "python3",
        "args": args,
        "options": options,
    }


# {
#   "責務": {"plain_engine": "素の kadoka_usi_engine の対局エンジン指定を作る"},
#   "引数": {"name": "表示名", "engine": "実行ファイル", "depth": "探索の深さ", "eval_terms": "評価項目の指定"},
#   "戻り値": {"spec": "command・options を持つ辞書"}
# }
def plain_engine(name: str, engine: str, depth: int, eval_terms: str) -> dict[str, Any]:
    return {"name": name, "command": engine, "options": {"Depth": depth, "EvalTerms": eval_terms}}


# {
#   "責務": {"build_config": "2 つのエンジンの対局設定（usi_match の設定）を作る"},
#   "引数": {"a": "エンジン a の指定", "b": "エンジン b の指定", "games": "局数（偶数）", "seed": "乱数種", "nodes": "go の nodes", "max_plies": "最大手数", "byoyomi_ms": "指定があれば nodes の代わりに 1 手の時間（ミリ秒）で揃える。同一計算量を実時間で揃える時に使う"},
#   "戻り値": {"config": "usi_match の設定辞書（jobs は 1 に固定）"}
# }
def build_config(a: dict[str, Any], b: dict[str, Any], games: int, seed: int, nodes: int, max_plies: int, byoyomi_ms: Optional[int] = None) -> dict[str, Any]:
    return {
        "engines": {"a": a, "b": b},
        "match": {
            "games": games,
            "seed": seed,
            "go": {"time_control": "per_move", "byoyomi_ms": byoyomi_ms} if byoyomi_ms else {"time_control": "per_move", "nodes": nodes},
            "max_plies": max_plies,
            "opening_plies": 8,
            "jobs": 1,
            "timeout_margin_ms": 20000,
            "pass_threshold": 0.55,
        },
    }


# {
#   "責務": {"plan_arms": "各方式（腕）と scalar 基準の同一計算量の対局設定を作る"},
#   "引数": {"arms": "方式の名前の列", "engine": "kadoka_usi_engine", "games": "局数", "workdir": "出力先", "depth": "探索の深さ", "nodes": "go の nodes", "max_plies": "最大手数"},
#   "戻り値": {"matches": "(名前, 設定, トレース) の列"}
# }
def plan_arms(arms: list[str], engine: str, games: int, workdir: Path, depth: int, nodes: int, max_plies: int, byoyomi_ms: Optional[int] = None) -> list[tuple[str, dict[str, Any], Optional[str]]]:
    scalar = plain_engine("kadoka_scalar", engine, depth, DEFAULT_EVAL)
    matches: list[tuple[str, dict[str, Any], Optional[str]]] = []
    for arm in arms:
        spec = ARMS[arm]
        trace = str(workdir / f"trace_arm_{arm}.jsonl")
        hirumae = hirumae_engine(f"hirumae_{arm}", engine, spec["margin"], spec["policy"], depth, trace, extra=spec["extra"])
        matches.append((f"arm_{arm}_vs_scalar", build_config(hirumae, scalar, games, DEFAULT_SEED, nodes, max_plies, byoyomi_ms), trace))
    return matches


# {
#   "責務": {"plan_heldout": "ある方式と scalar 基準が、Pool の held-out 相手とそれぞれ対局する設定を作る"},
#   "引数": {"arm": "方式の名前", "engine": "kadoka_usi_engine", "games": "局数", "workdir": "出力先", "depth": "探索の深さ", "nodes": "go の nodes", "max_plies": "最大手数", "roles": "使う相手の役割"},
#   "戻り値": {"matches": "(名前, 設定, トレース) の列"}
# }
def plan_heldout(arm: str, engine: str, games: int, workdir: Path, depth: int, nodes: int, max_plies: int, roles: tuple[str, ...] = ("heldout",), byoyomi_ms: Optional[int] = None) -> list[tuple[str, dict[str, Any], Optional[str]]]:
    scalar = plain_engine("kadoka_scalar", engine, depth, DEFAULT_EVAL)
    spec = ARMS[arm]
    matches: list[tuple[str, dict[str, Any], Optional[str]]] = []
    for opp_name, opp in POOL_OPPONENTS.items():
        if opp["role"] not in roles:
            continue
        opponent = plain_engine(opp_name, engine, opp["depth"], opp["eval"])
        trace = str(workdir / f"trace_held_{arm}_{opp_name}.jsonl")
        hirumae = hirumae_engine(f"hirumae_{arm}", engine, spec["margin"], spec["policy"], depth, trace, extra=spec["extra"])
        matches.append((f"held_{arm}_vs_{opp_name}", build_config(hirumae, opponent, games, DEFAULT_SEED, nodes, max_plies, byoyomi_ms), trace))
        matches.append((f"held_scalar_vs_{opp_name}", build_config(dict(scalar), opponent, games, DEFAULT_SEED, nodes, max_plies, byoyomi_ms), None))
    return matches


# {
#   "責務": {"plan_matches": "実行する対局の一覧（名前と設定）を作る"},
#   "処理": ["ab: 期待値を探索に合わせた真昼のほうき星と scalar 基準を同一条件で対局させる", "ab_leaf: 末端の分布をそのまま使う方式と scalar 基準を対局させる", "ab_tie: 幅 0（同点の中だけ分布を使う）と scalar 基準を対局させる", "pool: 真昼のほうき星と scalar 基準が、各 Pool 相手と同じ条件で対局する"],
#   "引数": {"roles": "使う Pool 相手の役割（training・heldout）", "stage": "ab・pool・all", "engine": "kadoka_usi_engine のパス", "ab_games": "A/B の局数", "pool_games": "Pool 対局の局数", "workdir": "出力先"},
#   "戻り値": {"matches": "(名前, 設定, トレースの出力先) の列"}
# }
def plan_matches(stage: str, engine: str, ab_games: int, pool_games: int, workdir: Path, margin_cp: int = DEFAULT_MARGIN_CP,
                 depth: int = DEFAULT_DEPTH, nodes: int = DEFAULT_NODES, max_plies: int = DEFAULT_MAX_PLIES,
                 roles: tuple[str, ...] = ("training", "heldout")) -> list[tuple[str, dict[str, Any], Optional[str]]]:
    scalar = plain_engine("kadoka_scalar", engine, depth, DEFAULT_EVAL)
    matches: list[tuple[str, dict[str, Any], Optional[str]]] = []
    if stage in ("ab_leaf", "all"):
        # 末端の分布をそのまま使う方式（期待値を探索に合わせない）。比較のために残す。
        trace = str(workdir / "trace_ab_leaf.jsonl")
        hirumae = hirumae_engine("hirumae_leaf", engine, margin_cp, "adaptive", depth, trace, 0.0)
        matches.append(("ab_leaf_vs_scalar", build_config(hirumae, scalar, ab_games, DEFAULT_SEED, nodes, max_plies), trace))
    if stage in ("ab_tie", "all"):
        # 幅 0（探索の評価値が最善手と同じ手の中だけで分布を使う）。探索量が scalar 基準にほぼ等しい対照。
        trace = str(workdir / "trace_ab_tie.jsonl")
        hirumae = hirumae_engine("hirumae_tiebreak", engine, 0, "adaptive", depth, trace)
        matches.append(("ab_tiebreak_vs_scalar", build_config(hirumae, scalar, ab_games, DEFAULT_SEED, nodes, max_plies), trace))
    if stage in ("ab_ev", "all"):
        # 期待値だけで選ぶ（探索の評価値の順になる）。scalar と同じ手になるはずで、候補手の探索量の増加だけを測る対照。
        trace = str(workdir / "trace_ab_ev.jsonl")
        hirumae = hirumae_engine("hirumae_evonly", engine, margin_cp, "ev", depth, trace)
        matches.append(("ab_evonly_vs_scalar", build_config(hirumae, scalar, ab_games, DEFAULT_SEED, nodes, max_plies), trace))
    if stage in ("ab", "all"):
        trace = str(workdir / "trace_ab.jsonl")
        hirumae = hirumae_engine("hirumae_anchored", engine, margin_cp, "adaptive", depth, trace)
        matches.append(("ab_anchored_vs_scalar", build_config(hirumae, scalar, ab_games, DEFAULT_SEED, nodes, max_plies), trace))
    if stage in ("pool", "all"):
        for opp_name, spec in POOL_OPPONENTS.items():
            if spec["role"] not in roles:
                continue
            opponent = plain_engine(opp_name, engine, spec["depth"], spec["eval"])
            trace = str(workdir / f"trace_pool_{opp_name}.jsonl")
            hirumae = hirumae_engine("hirumae_anchored", engine, margin_cp, "adaptive", depth, trace)
            matches.append((f"pool_hirumae_vs_{opp_name}", build_config(hirumae, opponent, pool_games, DEFAULT_SEED, nodes, max_plies), trace))
            matches.append((f"pool_scalar_vs_{opp_name}", build_config(dict(scalar), opponent, pool_games, DEFAULT_SEED, nodes, max_plies), None))
    return matches


# {
#   "責務": {"summarize_match": "1 本の対局の出力（games.jsonl）から、勝率・区間・遅延・逸脱率をまとめる"},
#   "処理": ["a の勝ち・負け・引き分けを数える", "引き分けを 0.5 として得点と Wilson 区間を求める", "a と b それぞれの 1 手の所要時間（平均・p95）を求める", "トレースがあれば方針の逸脱率を求める"],
#   "引数": {"out_dir": "usi_match の出力先", "trace": "トレースファイル（無ければ None）", "threshold": "勝率の合格閾値"},
#   "戻り値": {"summary": "JSON に変換できる辞書。局が無ければ games が 0"}
# }
def summarize_match(out_dir: Path, trace: Optional[str], threshold: float = 0.55) -> dict[str, Any]:
    games = [json.loads(line) for line in (out_dir / "games.jsonl").read_text(encoding="utf-8").splitlines() if line.strip()]
    n = len(games)
    wins = sum(g["result"] == "a_win" for g in games)
    losses = sum(g["result"] == "b_win" for g in games)
    draws = sum(g["result"] == "draw" for g in games)
    points = wins + 0.5 * draws
    lower, upper = wilson_interval(points, n)
    times: dict[str, list[float]] = {"a": [], "b": []}
    for g in games:
        black = "a" if g["a_is_black"] else "b"
        for entry in g["move_times"]:
            who = black if entry["color"] == "black" else ("b" if black == "a" else "a")
            times[who].append(float(entry["elapsed_ms"]))
    latency = {}
    for who, values in times.items():
        values.sort()
        latency[who] = {
            "moves": len(values),
            "mean_ms": round(sum(values) / len(values), 2) if values else None,
            "p95_ms": round(values[int(0.95 * (len(values) - 1))], 2) if values else None,
        }
    summary: dict[str, Any] = {
        "games": n,
        "a_win": wins,
        "b_win": losses,
        "draw": draws,
        "score": round(points / n, 4) if n else None,
        "wilson_lower": round(lower, 4),
        "wilson_upper": round(upper, 4),
        "verdict": judge(lower, upper, threshold),
        "latency_ms": latency,
    }
    if trace and Path(trace).exists():
        records = [json.loads(line) for line in Path(trace).read_text(encoding="utf-8").splitlines() if line.strip()]
        if records:
            summary["policy_trace"] = {
                "moves": len(records),
                "deviation_rate": round(sum(r["deviated"] for r in records) / len(records), 4),
                "policy_counts": {p: sum(r["policy"] == p for r in records) for p in ("ev", "safe", "upside")},
                "mean_candidates_considered": round(sum(r["considered"] for r in records) / len(records), 2),
                "mean_child_nodes": round(sum(r["child_nodes"] or 0 for r in records) / len(records), 1),
            }
    return summary


# {
#   "責務": {"elo_from_score": "得点率から Elo 差を求める（0 と 1 は ±400 に丸める）"},
#   "引数": {"score": "得点率（0〜1）"},
#   "戻り値": {"elo": "Elo 差"}
# }
def elo_from_score(score: float) -> float:
    import math

    clipped = min(max(score, 0.01), 0.99)
    return round(400.0 * math.log10(clipped / (1.0 - clipped)), 1)


# {
#   "責務": {"run_matches": "対局を 1 本ずつ順に実行し、結果をまとめた報告を返す"},
#   "処理": ["設定を書き出す", "usi_match.py を実行する（既に summary.json があれば再実行しない）", "結果をまとめる"],
#   "引数": {"matches": "plan_matches の結果", "workdir": "出力先", "execute": "偽なら実行せず、出力済みの結果だけをまとめる"},
#   "戻り値": {"results": "対局名から summarize_match の辞書への対応"},
#   "副作用": "設定ファイルと対局の出力を workdir へ書く。子プロセスを起動する"
# }
def run_matches(matches: list[tuple[str, dict[str, Any], Optional[str]]], workdir: Path, execute: bool) -> dict[str, Any]:
    results: dict[str, Any] = {}
    for name, config, trace in matches:
        out_dir = workdir / name
        config_path = workdir / f"{name}.json"
        config_path.parent.mkdir(parents=True, exist_ok=True)
        config_path.write_text(json.dumps(config, ensure_ascii=False, indent=2), encoding="utf-8")
        if execute and not (out_dir / "summary.json").exists():
            subprocess.run(
                [sys.executable, str(REPO_ROOT / "tools" / "usi_match" / "usi_match.py"), "--config", str(config_path), "--out", str(out_dir), "--jobs", "1"],
                check=True,
            )
        if (out_dir / "games.jsonl").exists():
            results[name] = summarize_match(out_dir, trace)
    return results


# {
#   "責務": {"main": "引数を読み、計画・実行・報告を行う"},
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"exit_code": "正常終了は 0"}
# }
def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="真昼のほうき星の League 登録と対局測定")
    parser.add_argument("--engine", required=True, help="kadoka_usi_engine の実行ファイル")
    parser.add_argument("--workdir", required=True)
    parser.add_argument("--stage", choices=("ab", "ab_leaf", "ab_tie", "ab_ev", "pool", "all"), default="all")
    parser.add_argument("--ab-games", type=int, default=100)
    parser.add_argument("--pool-games", type=int, default=30)
    parser.add_argument("--arms", nargs="+", choices=list(ARMS), default=None, help="方式ごとの A/B（scalar 基準と対局）")
    parser.add_argument("--heldout-arm", choices=list(ARMS), default=None, help="この方式と scalar 基準の held-out 相手との対局")
    parser.add_argument("--depth", type=int, default=DEFAULT_DEPTH)
    parser.add_argument("--byoyomi", type=int, default=None, help="指定すると nodes の代わりに 1 手の時間（ミリ秒）で揃える")
    parser.add_argument("--nodes", type=int, default=DEFAULT_NODES)
    parser.add_argument("--max-plies", type=int, default=DEFAULT_MAX_PLIES)
    parser.add_argument("--roles", nargs="+", default=["training", "heldout"], choices=["training", "heldout"])
    parser.add_argument("--report", default=None, help="結果の JSON の出力先")
    parser.add_argument("--summarize-only", action="store_true", help="対局を実行せず、出力済みの結果だけをまとめる")
    args = parser.parse_args(argv)
    workdir = Path(args.workdir)
    if args.arms:
        matches = plan_arms(args.arms, args.engine, args.ab_games, workdir, args.depth, args.nodes, args.max_plies, args.byoyomi)
    elif args.heldout_arm:
        matches = plan_heldout(args.heldout_arm, args.engine, args.pool_games, workdir, args.depth, args.nodes, args.max_plies, byoyomi_ms=args.byoyomi)
    else:
        matches = plan_matches(args.stage, args.engine, args.ab_games, args.pool_games, workdir, roles=tuple(args.roles))
    results = run_matches(matches, workdir, not args.summarize_only)
    report = {"conditions": {"depth": args.depth, "nodes": args.nodes, "byoyomi_ms": args.byoyomi, "max_plies": args.max_plies, "eval": DEFAULT_EVAL, "margin_cp": DEFAULT_MARGIN_CP, "anchor_scale_cp": DEFAULT_ANCHOR_SCALE_CP, "seed": DEFAULT_SEED, "jobs": 1}, "matches": results}
    if args.report:
        Path(args.report).write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
