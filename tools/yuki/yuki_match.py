#!/usr/bin/env python3
"""ユキムラの 2 つの構成（重み・探索構成）を同一ノード数で並列に対局させ、統計判定つきで結果を書く（Issue #305）。出力は yuki_same_compute.py へ渡せる形式。"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import yuki_stats  # noqa: E402

EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"MatchError": "対局の実行の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"MatchError": "CLI の実行失敗・局数の不正のとき送出される"}
# }
class MatchError(Exception):
    pass


# {
#   "責務": {"run_parallel_match": "kadoka_yuki_cli match を複数の乱数種に分けて並列に実行し、結果を合算する"},
#   "処理": ["局数を job 数で分ける（各 job は先後入れ替えの偶数局）", "各 job を別の seed で実行する", "勝ち・負け・引き分けと局の記録を合算する", "出力フォルダへ games.jsonl・summary.json・compute.json・stats.json を書く"],
#   "引数": {"cli": "kadoka_yuki_cli", "a_args": "A（候補）の引数（--weights-a と --options-a）", "b_args": "B（基準）の引数", "games": "総局数（job 数 x 2 の倍数）", "jobs": "並列数", "nodes": "1手のノード数", "max_plies": "手数上限", "seed": "基準の乱数種", "out_dir": "出力フォルダ", "min_games": "判定に必要な局数"},
#   "戻り値": {"summary": "a_win・b_win・draw・games と統計・判定を持つ辞書"},
#   "副作用": "out_dir にファイルを書く",
#   "エラー": {"MatchError": "局数が job 数 x 2 の倍数でない、または CLI が失敗したとき"}
# }
def run_parallel_match(cli: Path, a_args: list[str], b_args: list[str], games: int, jobs: int, nodes: int, max_plies: int, seed: int, out_dir: Path, min_games: int) -> dict:
    if jobs < 1 or games % (2 * jobs) != 0:
        raise MatchError("games は jobs x 2 の倍数です")
    per_job = games // jobs
    out_dir.mkdir(parents=True, exist_ok=True)

    def one(job: int) -> dict:
        part = out_dir / f"part{job}"
        part.mkdir(exist_ok=True)
        command = [str(cli), "match", *a_args, *b_args, "--games", str(per_job), "--nodes", str(nodes), "--max-plies", str(max_plies), "--seed", str(seed + job * 1000 + 1), "--out-dir", str(part)]
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode != 0:
            raise MatchError(f"match に失敗しました: {result.stderr.strip()}")
        return {"summary": json.loads((part / "summary.json").read_text(encoding="utf-8")), "games": (part / "games.jsonl").read_text(encoding="utf-8")}

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        parts = list(pool.map(one, range(jobs)))
    wins = sum(p["summary"]["a_win"] for p in parts)
    losses = sum(p["summary"]["b_win"] for p in parts)
    draws = sum(p["summary"]["draw"] for p in parts)
    rows = []
    for job, part in enumerate(parts):
        for line in part["games"].splitlines():
            row = json.loads(line)
            row["game"] = job * per_job + row["game"]
            rows.append(row)
    (out_dir / "games.jsonl").write_text("".join(json.dumps(r, ensure_ascii=False) + "\n" for r in rows), encoding="utf-8")
    summary = {"games": wins + losses + draws, "a_win": wins, "b_win": losses, "draw": draws}
    (out_dir / "summary.json").write_text(json.dumps(summary), encoding="utf-8")
    (out_dir / "compute.json").write_text(json.dumps({"format": "kadoka.yuki_compute.v1", "node_limit": nodes, "hash_mb": 16, "threads": 1}), encoding="utf-8")
    stats = yuki_stats.score_stats(wins, draws, losses)
    result = {**summary, **stats, "min_games": min_games, "verdict": yuki_stats.verdict(stats, min_games)}
    (out_dir / "stats.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return result


# {
#   "責務": {"main": "候補（A）と基準（B）の並列対局を実行し、統計判定を表示する"},
#   "処理": ["引数を読む", "run_parallel_match を呼ぶ", "結果を JSON で表示する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="同一ノード数の並列対局と統計判定")
    parser.add_argument("--cli", required=True, type=Path)
    parser.add_argument("--weights-a", required=True)
    parser.add_argument("--weights-b", required=True)
    parser.add_argument("--options-a", default="")
    parser.add_argument("--options-b", default="")
    parser.add_argument("--games", type=int, default=400, help="総局数（jobs x 2 の倍数。統計判定に必要な局数は yuki_stats.required_games）")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--nodes", type=int, required=True)
    parser.add_argument("--max-plies", type=int, default=160)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--min-games", type=int, default=yuki_stats.required_games())
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        result = run_parallel_match(
            args.cli, ["--weights-a", args.weights_a, "--options-a", args.options_a], ["--weights-b", args.weights_b, "--options-b", args.options_b],
            args.games, args.jobs, args.nodes, args.max_plies, args.seed, args.out, args.min_games,
        )
        print(json.dumps(result, ensure_ascii=False, indent=2))
        return EXIT_OK
    except (MatchError, OSError, json.JSONDecodeError, KeyError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID


if __name__ == "__main__":
    sys.exit(main())
