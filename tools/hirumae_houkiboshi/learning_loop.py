#!/usr/bin/env python3
"""真昼のほうき星の自己対局による強化の循環（#308、D-54）。

対局 → 棋譜 → 学習 → 再対局 を回す。1 循環は次のとおり。
1. 現在のモデルで、自分の Pool（scalar 基準と Pool 相手）と対局し、棋譜（games.jsonl）を得る。
2. 初期データと、これまでの全循環の棋譜から、分布 Value を学習し直す（train_value.py）。
3. 新しいモデルと直前のモデルを、同一計算量（同じ Depth・nodes・評価・方針）で対局させ、強さの変化を記録する。

対局の並列数は 1 に固定する。結果は循環ごとの JSON にまとめる。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import Any, Optional

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import league_run as lr  # noqa: E402

# 初期データ（学習前に既にある自己対局。軽量リーグのデータは使わない。理由は設計書 14 節）。
INITIAL_DATA = sorted((HERE / "data").glob("*.jsonl"))
# 棋譜を得る相手（scalar 基準と、学習に使った型の Pool 相手）。
GENERATION_OPPONENTS = ("scalar", "kadoka_d3_mat")


# {
#   "責務": {"newest_checkpoint": "学習の出力ディレクトリから、更新時刻が最新のチェックポイントを返す"},
#   "引数": {"directory": "チェックポイントのディレクトリ"},
#   "戻り値": {"path": "最新のチェックポイントのパス"},
#   "エラー": {"FileNotFoundError": "1 つも無い時に送出される"}
# }
def newest_checkpoint(directory: Path) -> Path:
    found = sorted(directory.glob("*.json"), key=lambda p: p.stat().st_mtime)
    if not found:
        raise FileNotFoundError(f"チェックポイントがありません: {directory}")
    return found[-1]


# {
#   "責務": {"plan_generation": "現在のモデルが自分の Pool と対局する設定（棋譜を得る対局）を作る"},
#   "引数": {"engine": "kadoka_usi_engine", "checkpoint": "現在のモデル", "games": "相手 1 つあたりの局数", "cycle": "循環の番号", "workdir": "出力先"},
#   "戻り値": {"matches": "(名前, 設定, トレースの出力先) の列。トレースは使わないため None"}
# }
def plan_generation(engine: str, checkpoint: str, games: int, cycle: int, workdir: Path) -> list[tuple[str, dict[str, Any], Optional[str]]]:
    matches: list[tuple[str, dict[str, Any], Optional[str]]] = []
    hirumae = lr.hirumae_engine("hirumae_gen", engine, lr.DEFAULT_MARGIN_CP, "adaptive", lr.DEFAULT_DEPTH, None, checkpoint=checkpoint)
    for opp in GENERATION_OPPONENTS:
        if opp == "scalar":
            other = lr.plain_engine("kadoka_scalar", engine, lr.DEFAULT_DEPTH, lr.DEFAULT_EVAL)
        else:
            spec = lr.POOL_OPPONENTS[opp]
            other = lr.plain_engine(opp, engine, spec["depth"], spec["eval"])
        # 循環ごとに seed を変え、同じ開始局面の棋譜を繰り返さない。
        seed = lr.DEFAULT_SEED + 1000 * (cycle + 1)
        matches.append((f"cycle{cycle}_gen_{opp}", lr.build_config(dict(hirumae), other, games, seed, lr.DEFAULT_NODES, lr.DEFAULT_MAX_PLIES), None))
    return matches


# {
#   "責務": {"plan_comparison": "新しいモデルと直前のモデルを同一計算量で対局させる設定を作る"},
#   "引数": {"engine": "kadoka_usi_engine", "new": "新しいチェックポイント", "old": "直前のチェックポイント", "games": "局数", "cycle": "循環の番号", "workdir": "出力先"},
#   "戻り値": {"match": "(名前, 設定, トレース) の 1 件"}
# }
def plan_comparison(engine: str, new: str, old: str, games: int, cycle: int) -> tuple[str, dict[str, Any], Optional[str]]:
    a = lr.hirumae_engine("hirumae_new", engine, lr.DEFAULT_MARGIN_CP, "adaptive", lr.DEFAULT_DEPTH, None, checkpoint=new)
    b = lr.hirumae_engine("hirumae_old", engine, lr.DEFAULT_MARGIN_CP, "adaptive", lr.DEFAULT_DEPTH, None, checkpoint=old)
    seed = lr.DEFAULT_SEED + 1000 * (cycle + 1) + 500
    return (f"cycle{cycle}_ab_new_vs_old", lr.build_config(a, b, games, seed, lr.DEFAULT_NODES, lr.DEFAULT_MAX_PLIES), None)


# {
#   "責務": {"train": "初期データと蓄積した棋譜から学習し、新しいチェックポイントのパスを返す"},
#   "処理": ["train_value.py を子プロセスで実行する（manifest は書き換えない）", "出力ディレクトリの最新のチェックポイントを返す"],
#   "引数": {"games_files": "学習に使う games.jsonl の列", "ckpt_dir": "チェックポイントの出力先", "report": "学習報告の出力先"},
#   "戻り値": {"path": "新しいチェックポイント"},
#   "副作用": "チェックポイントと報告を書く"
# }
def train(games_files: list[Path], ckpt_dir: Path, report: Path) -> Path:
    ckpt_dir.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [sys.executable, str(HERE / "train_value.py"), *map(str, games_files), "--checkpoint-dir", str(ckpt_dir), "--report", str(report), "--no-manifest"],
        check=True,
    )
    return newest_checkpoint(ckpt_dir)


# {
#   "責務": {"run_loop": "指定の回数だけ、対局 → 学習 → 同一計算量の比較 を繰り返し、循環ごとの記録を返す"},
#   "処理": ["現在のモデルで棋譜を得る", "全棋譜で学習する", "新旧を比較する", "記録を JSON に追記する"],
#   "引数": {"engine": "kadoka_usi_engine", "workdir": "出力先", "cycles": "循環の数", "gen_games": "棋譜を得る相手 1 つあたりの局数", "ab_games": "新旧比較の局数", "start": "最初のチェックポイント"},
#   "戻り値": {"records": "循環ごとの記録の列"},
#   "副作用": "対局・学習の出力を workdir に書く。子プロセスを起動する"
# }
def run_loop(engine: str, workdir: Path, cycles: int, gen_games: int, ab_games: int, start: Path) -> list[dict[str, Any]]:
    records: list[dict[str, Any]] = []
    current = start
    collected: list[Path] = list(INITIAL_DATA)
    for cycle in range(cycles):
        gen = plan_generation(engine, str(current), gen_games, cycle, workdir)
        lr.run_matches(gen, workdir, True)
        collected += [workdir / name / "games.jsonl" for name, _, _ in gen]
        new = train(collected, workdir / "checkpoints" / f"cycle{cycle}", workdir / f"cycle{cycle}_train_report.json")
        comparison = plan_comparison(engine, str(new), str(current), ab_games, cycle)
        result = lr.run_matches([comparison], workdir, True)[comparison[0]]
        records.append(
            {
                "cycle": cycle,
                "model_before": current.name,
                "model_after": new.name,
                "training_games_files": len(collected),
                "generation": {name: lr.summarize_match(workdir / name, None) for name, _, _ in gen},
                "new_vs_old": result,
            }
        )
        (workdir / "loop_report.json").write_text(json.dumps(records, ensure_ascii=False, indent=2), encoding="utf-8")
        current = new
    return records


# {
#   "責務": {"main": "引数を読み、循環を実行する"},
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"exit_code": "正常終了は 0"}
# }
def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="真昼のほうき星の自己対局による強化の循環")
    parser.add_argument("--engine", required=True)
    parser.add_argument("--workdir", required=True, type=Path)
    parser.add_argument("--cycles", type=int, default=2)
    parser.add_argument("--gen-games", type=int, default=12)
    parser.add_argument("--ab-games", type=int, default=30)
    parser.add_argument("--start", type=Path, required=True, help="最初のチェックポイント")
    args = parser.parse_args(argv)
    records = run_loop(args.engine, args.workdir, args.cycles, args.gen_games, args.ab_games, args.start)
    print(json.dumps(records, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
