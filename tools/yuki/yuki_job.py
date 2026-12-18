#!/usr/bin/env python3
"""ユキムラの学習ループを、AI 作成ツールの GUI（#98 AI 作成UI・#99 学習・評価UI）から操作するジョブ口（Issue #305, D-55）。開始・進捗・停止・結果取得を JSON で返す。CLI は補助の入口。"""

from __future__ import annotations

import argparse
import json
import os
import signal
import subprocess
import sys
import time
from pathlib import Path

EXIT_OK = 0
EXIT_INVALID = 3
LOOP_SCRIPT = Path(__file__).with_name("yuki_loop.py")


# {
#   "責務": {"JobError": "ジョブ操作の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"JobError": "既に実行中・フォルダが不正のとき送出される"}
# }
class JobError(Exception):
    pass


# {
#   "責務": {"read_json": "JSON ファイルを読み、無ければ None を返す"},
#   "引数": {"path": "ファイル"},
#   "戻り値": {"value": "読んだ値または None"}
# }
def read_json(path: Path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


# {
#   "責務": {"start_job": "任意のコマンドを別セッションの背景ジョブとして開始し、終了コードをファイルへ残す"},
#   "処理": ["実行中なら拒否する", "STOP・exit_code など前回の印を消す", "sh のラッパーで実行し、終了後に exit_code を書く", "pid と開始時刻を job.json へ書く"],
#   "引数": {"job_dir": "ジョブのフォルダ（学習ループの作業フォルダと同じ）", "command": "実行するコマンド列"},
#   "戻り値": {"info": "job_dir と pid を持つ辞書"},
#   "副作用": "背景プロセスを起動し、job_dir にファイルを書く",
#   "エラー": {"JobError": "既に実行中のとき"}
# }
def start_job(job_dir: Path, command: list[str]) -> dict:
    job_dir.mkdir(parents=True, exist_ok=True)
    if status(job_dir)["state"] == "running":
        raise JobError("既に実行中のジョブがあります")
    for name in ("STOP", "exit_code", "progress.json"):
        (job_dir / name).unlink(missing_ok=True)
    log = open(job_dir / "job.log", "ab")
    process = subprocess.Popen(
        ["sh", "-c", '"$@"; echo $? > "$0/exit_code"', str(job_dir), *command],
        stdout=log, stderr=log, stdin=subprocess.DEVNULL, start_new_session=True,
    )
    info = {"job_dir": str(job_dir), "pid": process.pid, "started": time.time(), "command": command}
    (job_dir / "job.json").write_text(json.dumps(info, ensure_ascii=False), encoding="utf-8")
    return info


# {
#   "責務": {"status": "ジョブの状態と進捗を返す（GUI の進捗表示用）"},
#   "処理": ["job.json が無ければ none", "exit_code があれば 0 は completed、STOP があれば stopped、それ以外は failed", "無ければ pid が生きていれば running、死んでいれば STOP があれば stopped、無ければ failed", "progress.json の周回・段階を添える"],
#   "引数": {"job_dir": "ジョブのフォルダ"},
#   "戻り値": {"status": "state（none・running・completed・stopped・failed）、progress、exit_code、log_tail を持つ辞書"}
# }
def status(job_dir: Path) -> dict:
    info = read_json(job_dir / "job.json")
    if info is None:
        return {"state": "none"}
    progress = read_json(job_dir / "progress.json")
    code_text = (job_dir / "exit_code").read_text(encoding="utf-8").strip() if (job_dir / "exit_code").exists() else None
    if code_text is not None:
        code = int(code_text) if code_text.lstrip("-").isdigit() else -1
        state = "completed" if code == 0 else "stopped" if (job_dir / "STOP").exists() else "failed"
    else:
        code = None
        try:
            try:
                os.waitpid(info["pid"], os.WNOHANG)
            except ChildProcessError:
                pass
            os.killpg(info["pid"], 0)
            state = "running"
        except OSError:
            state = "stopped" if (job_dir / "STOP").exists() else "failed"
    log_path = job_dir / "job.log"
    tail = log_path.read_text(encoding="utf-8", errors="replace")[-400:] if log_path.exists() else ""
    return {"state": state, "progress": progress, "exit_code": code, "log_tail": tail}


# {
#   "責務": {"stop_job": "ジョブへ停止を要求し、実行中の子プロセスも止める"},
#   "処理": ["STOP を書く（ループは段階の境目で止まる）", "プロセスグループへ SIGTERM を送る"],
#   "引数": {"job_dir": "ジョブのフォルダ"},
#   "戻り値": {"requested": "実行中で停止を送ったとき True"},
#   "副作用": "STOP を書き、プロセスを終了させる"
# }
def stop_job(job_dir: Path) -> bool:
    info = read_json(job_dir / "job.json")
    if info is None or status(job_dir)["state"] != "running":
        return False
    (job_dir / "STOP").write_text("stop", encoding="utf-8")
    try:
        os.killpg(info["pid"], signal.SIGTERM)
    except OSError:
        return False
    return True


# {
#   "責務": {"job_result": "ジョブの結果（周回ごとの記録と現行の重みの場所）を返す"},
#   "引数": {"job_dir": "ジョブのフォルダ"},
#   "戻り値": {"result": "rounds（loop_log.json の内容）、current_weights（採用済みの最新の重み。無ければ None）、output_dir"}
# }
def job_result(job_dir: Path) -> dict:
    weights = job_dir / "current_weights.txt"
    return {"rounds": read_json(job_dir / "loop_log.json") or [], "current_weights": weights.read_text(encoding="utf-8").strip() if weights.exists() else None, "output_dir": str(job_dir)}


# {
#   "責務": {"loop_command": "yuki_loop.py の実行コマンド列を作る"},
#   "引数": {"job_dir": "作業フォルダ", "loop_args": "yuki_loop.py の引数（--root は付けない）"},
#   "戻り値": {"command": "コマンド列"}
# }
def loop_command(job_dir: Path, loop_args: list[str]) -> list[str]:
    return [sys.executable, str(LOOP_SCRIPT), "--root", str(job_dir), *loop_args]


# {
#   "責務": {"count_league_games": "リーグの棋譜フォルダにある対局数（games.jsonl 系の行数）を数える"},
#   "処理": ["フォルダ配下の *.jsonl を再帰的に探す", "空行でない行を 1 局として数える"],
#   "引数": {"games_dir": "リーグの棋譜フォルダ"},
#   "戻り値": {"count": "対局数"}
# }
def count_league_games(games_dir: Path) -> int:
    total = 0
    for path in sorted(games_dir.rglob("*.jsonl")):
        total += sum(1 for line in path.read_text(encoding="utf-8", errors="replace").splitlines() if line.strip())
    return total


# {
#   "責務": {"maybe_trigger": "リーグの対局が N 局増えるごとに、学習ジョブを開始する（D-56。N は GUI で設定。終局ごとは N=1、リアルタイムは小さい N）"},
#   "処理": ["前回の起動時点の対局数（trigger.json）との差を求める", "N 局以上増え、ジョブが実行中でなければ start_job する", "起動したら対局数を trigger.json へ記録する"],
#   "引数": {"job_dir": "ジョブのフォルダ", "games_dir": "リーグの棋譜フォルダ", "every_games": "N（1 以上）", "command": "起動する学習ジョブのコマンド列"},
#   "戻り値": {"info": "起動したときはジョブの情報、しないときは None"},
#   "副作用": "ジョブを起動し、trigger.json を書く",
#   "エラー": {"JobError": "N が 1 未満のとき"}
# }
def maybe_trigger(job_dir: Path, games_dir: Path, every_games: int, command: list[str]) -> dict | None:
    if every_games < 1:
        raise JobError("N は 1 以上にしてください")
    job_dir.mkdir(parents=True, exist_ok=True)
    state = read_json(job_dir / "trigger.json") or {"last_count": 0}
    current = count_league_games(games_dir)
    if current - state["last_count"] < every_games or status(job_dir)["state"] == "running":
        return None
    info = start_job(job_dir, command)
    (job_dir / "trigger.json").write_text(json.dumps({"last_count": current}), encoding="utf-8")
    return info


# {
#   "責務": {"main": "ジョブ口の CLI（start・status・stop・result）を実行し、結果を JSON で表示する"},
#   "処理": ["引数を読む", "コマンドに応じて呼ぶ", "JSON を表示する"],
#   "引数": {"argv": "コマンドライン引数（start の後ろの -- 以降は yuki_loop.py へ渡す）"},
#   "戻り値": {"exit_code": "成功は 0、不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの学習ループのジョブ口")
    parser.add_argument("action", choices=("start", "status", "stop", "result", "trigger"))
    parser.add_argument("--job-dir", required=True, type=Path)
    parser.add_argument("--league-games-dir", type=Path, default=None, help="trigger のとき、リーグの棋譜フォルダ")
    parser.add_argument("--every-games", type=int, default=None, help="trigger のとき、N 局ごと（GUI で設定）")
    parser.add_argument("loop_args", nargs=argparse.REMAINDER, help="start のとき、-- の後ろに yuki_loop.py の引数")
    args = parser.parse_args(argv)
    try:
        if args.action == "start":
            rest = args.loop_args[1:] if args.loop_args[:1] == ["--"] else args.loop_args
            out = start_job(args.job_dir, loop_command(args.job_dir, rest))
        elif args.action == "trigger":
            if args.league_games_dir is None or args.every_games is None:
                raise JobError("trigger には --league-games-dir と --every-games が必要です")
            rest = args.loop_args[1:] if args.loop_args[:1] == ["--"] else args.loop_args
            out = {"started": maybe_trigger(args.job_dir, args.league_games_dir, args.every_games, loop_command(args.job_dir, rest)) is not None}
        elif args.action == "status":
            out = status(args.job_dir)
        elif args.action == "stop":
            out = {"requested": stop_job(args.job_dir)}
        else:
            out = job_result(args.job_dir)
    except (JobError, OSError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    print(json.dumps(out, ensure_ascii=False))
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
