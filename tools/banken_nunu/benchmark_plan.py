#!/usr/bin/env python3
"""番犬ヌーヌーの専用 benchmark の実行計画（#516、標準ライブラリのみ）。
専門モデル（番犬側、USI エンジン）を、通常学習 baseline と OpeningProvider-only baseline の 2 組それぞれと
tools/usi_match で対局させる設定 JSON を作ります。既定では設定の書き出しだけを行い、対局は `--run` を付けた時だけ、
1 組ずつ順に実行します（同時に重い対局を起動しません）。
区分（arm・bucket・fallback の数）の集計は未実装で、games.jsonl から benchmark.py の入力を作るのは #516 の残件です。
専門モデルの USI 化（#202 の分割 7）が main に無いため、番犬側のエンジンの command は caller が指定します。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from collections.abc import Callable, Mapping, Sequence
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
USI_MATCH_DIR = REPO / "tools" / "usi_match"
USI_MATCH_SCRIPT = USI_MATCH_DIR / "usi_match.py"
# python3 -I では実行ファイルのフォルダが sys.path に入らないため、明示的に加える
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(USI_MATCH_DIR))

import usi_match as um  # noqa: E402
from benchmark import BASELINES  # noqa: E402

DEFAULT_GAMES = 100  # 仮の値: #516（実測の対局数は実測後に定義）
DEFAULT_SEED = 1  # 仮の値: #516（対局の乱数の seed）
DEFAULT_NODES = 20000  # 仮の値: #516（1 手あたりの探索 nodes）
DEFAULT_JOBS = 1  # 仮の値: #516（対局は 1 件ずつ。並列の既定値は 1）
DEFAULT_MAX_PLIES = 320  # 仮の値: #516（usi_match の既定値と同じ）
DEFAULT_OPENING_PLIES = 8  # 仮の値: #516（usi_match の既定値と同じ）

# 実行の既定の関数（テストでは差し替える）
Runner = Callable[..., subprocess.CompletedProcess]


# 1 組分の usi_match 設定を作り、usi_match の検証を通す。
# {
#   "責務": {"build_pair_config": "番犬側（a）と baseline（b）の 1 組分の usi_match 設定を作る"},
#   "処理": [
#     "engines.a に番犬側、engines.b に baseline を入れる",
#     "match に games・seed・go・max_plies・opening_plies・jobs を入れる",
#     "usi_match.validate_config で検証し、既定値を補う"
#   ],
#   "引数": {
#     "banken": "番犬側のエンジン（name・command・args・options）",
#     "baseline": "baseline のエンジン（name・command・args・options）",
#     "games": "対局数（偶数。仮の値: #516）",
#     "seed": "乱数の seed（仮の値: #516）",
#     "go": "match.go（nodes など。仮の値: #516）",
#     "jobs": "並列数（既定は 1。仮の値: #516）"
#   },
#   "戻り値": {"config": "検証済みの usi_match 設定辞書"},
#   "エラー": {"ConfigError": "usi_match の仕様に合わない設定（対局数が奇数など）"}
# }
def build_pair_config(
    banken: Mapping[str, object],
    baseline: Mapping[str, object],
    *,
    games: int = DEFAULT_GAMES,
    seed: int = DEFAULT_SEED,
    go: Mapping[str, object] | None = None,
    jobs: int = DEFAULT_JOBS,
) -> dict:
    if go is None:
        go = {"nodes": DEFAULT_NODES}  # 仮の値: #516
    cfg = {
        "engines": {"a": dict(banken), "b": dict(baseline)},
        "match": {
            "games": games,
            "seed": seed,
            "go": dict(go),
            "max_plies": DEFAULT_MAX_PLIES,
            "opening_plies": DEFAULT_OPENING_PLIES,
            "jobs": jobs,
        },
    }
    return um.validate_config(cfg)


# baseline ごとの対局の設定を作る。baseline の名前は BASELINES と完全に一致させる。
# {
#   "責務": {"build_plan": "2 組の baseline それぞれについて、usi_match の設定を作る"},
#   "処理": ["baselines の名前が BASELINES と一致するか検査する", "BASELINES の順に build_pair_config で作る"],
#   "引数": {
#     "banken": "番犬側のエンジン",
#     "baselines": "baseline 名から、そのエンジンの辞書",
#     "games": "対局数（仮の値: #516）",
#     "seed": "乱数の seed（仮の値: #516）",
#     "go": "match.go（仮の値: #516）",
#     "jobs": "並列数（仮の値: #516）"
#   },
#   "戻り値": {"plan": "baseline 名から usi_match の設定辞書（BASELINES の順）"},
#   "エラー": {"ValueError": "baseline の名前が BASELINES と一致しない時", "ConfigError": "usi_match の仕様に合わない設定"}
# }
def build_plan(
    banken: Mapping[str, object],
    baselines: Mapping[str, Mapping[str, object]],
    *,
    games: int = DEFAULT_GAMES,
    seed: int = DEFAULT_SEED,
    go: Mapping[str, object] | None = None,
    jobs: int = DEFAULT_JOBS,
) -> dict[str, dict]:
    if set(baselines) != set(BASELINES):
        raise ValueError(f"baseline は {list(BASELINES)} の 2 組が必要です")
    return {
        name: build_pair_config(banken, baselines[name], games=games, seed=seed, go=go, jobs=jobs)
        for name in BASELINES
    }


# 設定を out_dir に「<baseline>.config.json」として書き出す。
# {
#   "責務": {"write_plan": "build_plan の設定を JSON ファイルとして out_dir に書く"},
#   "処理": ["out_dir を作る", "baseline ごとに設定を JSON で書く"],
#   "引数": {"plan": "baseline 名から設定辞書", "out_dir": "書き出し先"},
#   "戻り値": {"paths": "baseline 名からファイルのパス"},
#   "副作用": ["out_dir と設定ファイルを作る"],
#   "エラー": {"OSError": "書けない時"}
# }
def write_plan(plan: Mapping[str, Mapping[str, object]], out_dir: Path) -> dict[str, Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    paths: dict[str, Path] = {}
    for name in BASELINES:
        path = out_dir / f"{name}.config.json"
        path.write_text(json.dumps(plan[name], ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        paths[name] = path
    return paths


# baseline の対局を 1 組ずつ順に実行し、終了コードを集める。失敗したら残りは実行しない。
# {
#   "責務": {"run_plan": "設定を 1 組ずつ usi_match で実行し、失敗したら止める"},
#   "処理": [
#     "設定を out_dir に書く",
#     "BASELINES の順に、python3 -I usi_match.py --config --out を runner で実行する",
#     "終了コードが 0 以外なら残りを実行せず止める"
#   ],
#   "引数": {
#     "plan": "baseline 名から設定辞書",
#     "out_dir": "設定と結果の出力先（結果は out_dir/<baseline>/ に games.jsonl と summary.json）",
#     "runner": "subprocess.run と同じ呼び出し口（テストで差し替える）"
#   },
#   "戻り値": {"codes": "実行した baseline 名から終了コード"},
#   "副作用": ["対局を実行し、out_dir にファイルを作る（重い処理）"],
#   "エラー": {"OSError": "書けない・起動できない時"}
# }
def run_plan(plan: Mapping[str, Mapping[str, object]], out_dir: Path, runner: Runner = subprocess.run) -> dict[str, int]:
    paths = write_plan(plan, out_dir)
    codes: dict[str, int] = {}
    for name in BASELINES:
        cmd = [
            sys.executable,
            "-I",
            str(USI_MATCH_SCRIPT),
            "--config",
            str(paths[name]),
            "--out",
            str(out_dir / name),
        ]
        completed = runner(cmd, check=False)
        codes[name] = int(completed.returncode)
        if codes[name] != 0:
            break
    return codes


# CLI の引数を解析し、設定の書き出し（既定）または --run で 1 組ずつの対局を行う。
# {
#   "責務": {"main": "番犬側と 2 組の baseline の対局設定を作り、必要なら順に実行する"},
#   "処理": [
#     "引数を解析する（番犬側と baseline のコマンド、対局数、seed、nodes、出力先、--run）",
#     "build_plan で設定を作る",
#     "--run が無ければ write_plan で書き出して終わる",
#     "--run があれば run_plan で 1 組ずつ実行する"
#   ],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "成功 0、対局の失敗 1、入力や引数の誤り 2"},
#   "副作用": ["出力先に設定ファイルを書く。--run の時は対局を実行する（重い処理）"],
#   "エラー": {"ValueError": "入力が不正（終了コード 2）", "OSError": "書けない（終了コード 2）", "ConfigError": "入力が不正（終了コード 2）"}
# }
def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="番犬ヌーヌーの専用 benchmark の実行計画（#516）")
    parser.add_argument("--banken-name", default="banken_nunu")
    parser.add_argument("--banken-command", required=True)
    for name in BASELINES:
        flag = name.replace("_", "-")
        parser.add_argument(f"--{flag}-name", dest=f"{name}_name", default=name)
        parser.add_argument(f"--{flag}-command", dest=f"{name}_command", required=True)
    parser.add_argument("--games", type=int, default=DEFAULT_GAMES)
    parser.add_argument("--seed", type=int, default=DEFAULT_SEED)
    parser.add_argument("--nodes", type=int, default=DEFAULT_NODES)
    parser.add_argument("--jobs", type=int, default=DEFAULT_JOBS)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--run", action="store_true", help="設定を書くだけでなく、1 組ずつ対局を実行する（重い処理）")
    args = parser.parse_args(argv)
    try:
        banken = {"name": args.banken_name, "command": args.banken_command}
        baselines = {
            name: {"name": getattr(args, f"{name}_name"), "command": getattr(args, f"{name}_command")}
            for name in BASELINES
        }
        plan = build_plan(
            banken,
            baselines,
            games=args.games,
            seed=args.seed,
            go={"nodes": args.nodes},
            jobs=args.jobs,
        )
        if not args.run:
            write_plan(plan, args.out_dir)
            print(f"設定を書き出しました: {args.out_dir}")
            return 0
        codes = run_plan(plan, args.out_dir)
    except (ValueError, OSError, um.ConfigError) as exc:
        print(f"入力が不正です: {exc}", file=sys.stderr)
        return 2
    print(json.dumps({"exit_codes": codes}, ensure_ascii=False))
    return 0 if all(code == 0 for code in codes.values()) and len(codes) == len(BASELINES) else 1


if __name__ == "__main__":
    sys.exit(main())
