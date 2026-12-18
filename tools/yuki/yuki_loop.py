#!/usr/bin/env python3
"""ユキムラの自己対局学習ループ（Issue #305, D-54）。自己対局 → 棋譜（再評価つき教師）→ 学習 → 同一計算量の対戦（統計判定）→ 採用、を繰り返し、各周回の結果を記録する。"""

from __future__ import annotations

import argparse
import json
import random
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import yuki_match  # noqa: E402
import yuki_stats  # noqa: E402

EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"LoopError": "学習ループの実行の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"LoopError": "外部コマンドの失敗・引数の不正のとき送出される"}
# }
class LoopError(Exception):
    pass


# {
#   "責務": {"run_checked": "外部コマンドを実行し、失敗を LoopError にする"},
#   "引数": {"command": "実行するコマンド列", "env": "追加する環境変数（省略可）"},
#   "戻り値": {"stdout": "標準出力"},
#   "エラー": {"LoopError": "終了コードが 0 でないとき"}
# }
def run_checked(command: list[str], env: dict | None = None) -> str:
    import os

    full_env = {**os.environ, **(env or {})}
    result = subprocess.run(command, capture_output=True, text=True, env=full_env)
    if result.returncode != 0:
        raise LoopError(f"コマンドに失敗しました: {' '.join(command[:3])} ... {result.stderr.strip()[-400:]}")
    return result.stdout


# {
#   "責務": {"cap_external_rows": "外部の棋譜（初期データ）の行数を、全体に占める割合の上限以下に抑える"},
#   "処理": ["自前の行数 n と上限割合 c から、外部の許容行数を n*c/(1-c) とする", "外部の行を乱数で選ぶ", "自前の行と合わせて返す"],
#   "引数": {"own": "自己対局の行", "external": "外部の棋譜の行", "cap": "外部の割合の上限（0 以上 1 未満）", "rng": "乱数"},
#   "戻り値": {"rows": "混ぜた行（順序は乱数で入れ替え済み）"},
#   "エラー": {"LoopError": "cap が範囲外のとき"}
# }
def cap_external_rows(own: list[str], external: list[str], cap: float, rng: random.Random) -> list[str]:
    if not 0.0 <= cap < 1.0:
        raise LoopError("外部の割合の上限は 0 以上 1 未満にしてください")
    allowed = int(len(own) * cap / (1.0 - cap))
    chosen = rng.sample(external, min(allowed, len(external))) if external else []
    rows = own + chosen
    rng.shuffle(rows)
    return rows


# {
#   "責務": {"selfplay_round": "現行の重みで並列に自己対局し、再評価つき教師の行を集める"},
#   "処理": ["jobs 個の selfplay を別の乱数種で並列実行する", "出力の行を合算してファイルへ書く"],
#   "引数": {"cli": "kadoka_yuki_cli", "weights": "自己対局に使う重み", "old_weights": "旧版の静的評価に使う重み", "jobs": "並列数", "games": "1 job の局数", "seed": "基準の乱数種", "nodes": "指し手のノード数", "label_nodes": "再評価のノード数", "out": "出力ファイル"},
#   "戻り値": {"count": "書いた行数"},
#   "副作用": "out を書く",
#   "エラー": {"LoopError": "selfplay が失敗したとき"}
# }
def selfplay_round(cli: Path, weights: Path, old_weights: Path, jobs: int, games: int, seed: int, nodes: int, label_nodes: int, out: Path) -> int:
    def one(job: int) -> str:
        return run_checked([str(cli), "selfplay", "--weights", str(weights), "--old-weights", str(old_weights), "--games", str(games), "--seed", str(seed + job), "--nodes", str(nodes), "--label-nodes", str(label_nodes)])

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        outputs = list(pool.map(one, range(jobs)))
    lines = [line for text in outputs for line in text.splitlines() if line.strip()]
    out.write_text("".join(line + "\n" for line in lines), encoding="utf-8")
    return len(lines)


# {
#   "責務": {"train_round": "自己対局の行（と上限つきの外部行）から学習用データを作り、現行の重みから学習する"},
#   "処理": ["行を features つきの学習用の行へ変換する", "設定を書く", "yuki_train.py を torch の Python で実行する", "学習の記録を返す"],
#   "引数": {"args": "ループの引数", "round_dir": "周回の作業フォルダ", "rows": "教師データの行（targets つき）", "init": "学習の初期重み", "out": "出力する重み", "template": "設定の雛形（hidden_size など）"},
#   "戻り値": {"record": "yuki_train.py が標準出力へ書いた記録"},
#   "副作用": "round_dir にファイルを書く",
#   "エラー": {"LoopError": "変換または学習が失敗したとき"}
# }
def train_round(args: argparse.Namespace, round_dir: Path, rows: list[str], init: Path, out: Path, template: dict) -> dict:
    raw = round_dir / "rows.jsonl"
    raw.write_text("".join(row + "\n" for row in rows), encoding="utf-8")
    samples = round_dir / "samples.jsonl"
    run_checked([sys.executable, str(Path(__file__).with_name("yuki_features.py")), "dataset", "--input", str(raw), "--clip-cp", "1500", "--out", str(samples)])
    config = {**template, "data": str(samples)}
    config_path = round_dir / "config.json"
    config_path.write_text(json.dumps(config), encoding="utf-8")
    env = {"KADOKA_LEARNING_CORE_DIR": args.learning_core_dir} if args.learning_core_dir else None
    valid = max(1, len(rows) // 20)
    text = run_checked(
        [args.train_python, str(Path(__file__).with_name("yuki_train.py")), "--config", str(config_path), "--init", str(init), "--out", str(out), "--mix", args.mix,
         "--epochs", str(args.epochs), "--lr", str(args.lr), "--optimizer", "adam", "--device", args.device, "--batch-size", str(args.batch_size),
         "--checkpoint-dir", str(round_dir / "ckpt"), "--valid-count", str(valid)],
        env,
    )
    try:
        return json.loads(text)
    except json.JSONDecodeError as error:
        raise LoopError(f"学習の記録を読めません: {error}") from error


# {
#   "責務": {"write_progress": "GUI が読む進捗（progress.json）を書く"},
#   "処理": ["状態・周回・段階を辞書にする", "一時ファイルへ書いてから置き換える"],
#   "引数": {"root": "ループの作業フォルダ", "state": "running・stopped・completed のいずれか", "round_index": "現在の周回（1 始まり、開始前は 0）", "rounds": "総周回数", "stage": "selfplay・train・match・adopt・done のいずれか"},
#   "副作用": "root/progress.json を書く"
# }
def write_progress(root: Path, state: str, round_index: int, rounds: int, stage: str) -> None:
    temp = root / "progress.json.tmp"
    temp.write_text(json.dumps({"state": state, "round": round_index, "rounds": rounds, "stage": stage}, ensure_ascii=False), encoding="utf-8")
    temp.replace(root / "progress.json")


# {
#   "責務": {"stop_requested": "GUI の停止要求（root/STOP）があるかを返す"},
#   "引数": {"root": "ループの作業フォルダ"},
#   "戻り値": {"requested": "要求があれば True"}
# }
def stop_requested(root: Path) -> bool:
    return (root / "STOP").exists()


# {
#   "責務": {"run_loop": "自己対局学習ループを rounds 回まわし、各周回の同一計算量 A/B の結果を記録する"},
#   "処理": ["周回ごとに自己対局・学習・対戦を行う", "判定が adopt のときだけ候補を現行へ昇格する", "リプレイは直近 window 周回の自前行と、割合上限つきの外部行で作る", "loop_log.json へ周回の記録を書く", "各段階で progress.json を更新し、root/STOP があれば次の段階の前で止まる"],
#   "引数": {"args": "コマンドライン引数の名前空間"},
#   "戻り値": {"log": "周回ごとの記録のリスト"},
#   "副作用": "args.root の下にファイルを書く",
#   "エラー": {"LoopError": "外部コマンドの失敗・引数の不正のとき"}
# }
def run_loop(args: argparse.Namespace) -> list[dict]:
    root = args.root
    root.mkdir(parents=True, exist_ok=True)
    rng = random.Random(args.seed)
    template = json.loads(args.config.read_text(encoding="utf-8"))
    external: list[str] = []
    for path in args.external:
        external += [line for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]
    current = args.gen0
    previous = args.gen0
    own_by_round: list[list[str]] = []
    log: list[dict] = []
    write_progress(root, "running", 0, args.rounds, "selfplay")
    for index in range(1, args.rounds + 1):
        if stop_requested(root):
            write_progress(root, "stopped", index - 1, args.rounds, "done")
            return log
        round_dir = root / f"round{index:02d}"
        round_dir.mkdir(exist_ok=True)
        write_progress(root, "running", index, args.rounds, "selfplay")
        raw = round_dir / "selfplay.jsonl"
        count = selfplay_round(args.cli, current, previous, args.jobs, args.games_per_job, args.seed + index * 100, args.nodes, args.label_nodes, raw)
        own_by_round.append(raw.read_text(encoding="utf-8").splitlines())
        window_rows = [row for part in own_by_round[-args.window:] for row in part]
        rows = cap_external_rows(window_rows, external, args.external_cap, rng)
        if stop_requested(root):
            write_progress(root, "stopped", index, args.rounds, "done")
            return log
        write_progress(root, "running", index, args.rounds, "train")
        candidate = round_dir / "candidate.json"
        record = train_round(args, round_dir, rows, current, candidate, template)
        write_progress(root, "running", index, args.rounds, "match")
        match = yuki_match.run_parallel_match(
            args.cli, ["--weights-a", str(candidate), "--options-a", ""], ["--weights-b", str(current), "--options-b", ""],
            args.ab_games, args.jobs, args.ab_nodes, args.max_plies, args.seed + index * 7, round_dir / "ab", yuki_stats.required_games(),
        )
        adopted = match["verdict"] == "adopt"
        entry = {"round": index, "selfplay_rows": count, "own_rows": len(window_rows), "external_rows": len(rows) - len(window_rows), "train": record,
                 "ab": {k: match[k] for k in ("games", "a_win", "b_win", "draw", "rate", "lower", "upper", "verdict") if k in match}, "adopted": adopted}
        log.append(entry)
        (root / "loop_log.json").write_text(json.dumps(log, ensure_ascii=False, indent=2), encoding="utf-8")
        if adopted:
            previous, current = current, candidate
        (root / "current_weights.txt").write_text(str(current), encoding="utf-8")
    write_progress(root, "completed", args.rounds, args.rounds, "done")
    return log


# {
#   "責務": {"main": "自己対局学習ループの CLI を実行する"},
#   "処理": ["引数を読む", "run_loop を呼ぶ", "周回の記録を JSON で表示する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの自己対局学習ループ")
    parser.add_argument("--cli", required=True, type=Path)
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--gen0", required=True, type=Path, help="第 0 世代の重み（初期データで作ったもの）")
    parser.add_argument("--config", required=True, type=Path, help="学習設定の雛形（hidden_size など。data は周回ごとに差し替える）")
    parser.add_argument("--external", type=Path, nargs="*", default=[], help="初期データ（外部の棋譜。軽量リーグ等）の教師行。割合の上限つきで混ぜる")
    parser.add_argument("--external-cap", type=float, default=0.3, help="外部の行が学習データに占める割合の上限（過学習防止）")
    parser.add_argument("--rounds", type=int, required=True)
    parser.add_argument("--window", type=int, default=3, help="リプレイに使う直近の周回数")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--games-per-job", type=int, required=True)
    parser.add_argument("--nodes", type=int, default=2000)
    parser.add_argument("--label-nodes", type=int, default=20000)
    parser.add_argument("--ab-games", type=int, default=400)
    parser.add_argument("--ab-nodes", type=int, default=5000)
    parser.add_argument("--max-plies", type=int, default=160)
    parser.add_argument("--mix", default="search_result=6,game_result=2,old_checkpoint=1")
    parser.add_argument("--epochs", type=int, required=True)
    parser.add_argument("--lr", type=float, required=True)
    parser.add_argument("--batch-size", type=int, default=64)
    parser.add_argument("--device", choices=("auto", "cpu", "gpu"), default="auto")
    parser.add_argument("--train-python", default=sys.executable, help="torch を持つ Python")
    parser.add_argument("--learning-core-dir", default=None)
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args(argv)
    try:
        log = run_loop(args)
    except (LoopError, yuki_match.MatchError, OSError, json.JSONDecodeError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    print(json.dumps(log, ensure_ascii=False, indent=2))
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
