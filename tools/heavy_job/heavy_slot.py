#!/usr/bin/env python3
"""学習ジョブの実行本体（標準ライブラリのみ）。

run_heavy_slot.sh から呼ばれ、job.json の command を 1 コア（taskset -c 0）に固定して試行する。
学習率は固定の既定値を置かず、対数スケール [1e-5, 1e-1] を 9 点の粗い格子で測り、
最小点の周りを黄金分割で細かく探す。結果は results_dir/result.json に書く。

使い方:
  python3 heavy_slot.py <job.json>

job.json: {"command": ["...", "{lr}"], "results_dir": "...", "seed": 整数}
command の引数の中の {lr} は学習率、{seed} は seed に置き換える。
学習コマンドは最終行に {"val_loss": 数値} の JSON を出力する必要がある。
"""

# {
#   "責務": "学習ジョブの定義を検査し、学習率の探索を1コアで実行して result.json に結果を書く（モジュール全体）",
#   "処理": ["job.json を検査する", "9点の粗い格子で検証損失を測る", "最小点の周りを黄金分割で探す", "最良の試行を選ぶ", "result.json を書く"],
#   "引数": "job.json のパス（main の argv[1]）",
#   "戻り値": "終了コード（0: 成功、それ以外: 失敗の理由。詳細は設計書の終了コード表）",
#   "エラー": {"JobError": "job.json の形式が不正", "TrialFailed": "探索中の試行が失敗した（内部用、終了コードへ変換する）"},
#   "補足": ["標準ライブラリのみを使う", "学習率の既定値を持たない", "失敗は result.json と終了コードに残し、握りつぶさない"]
# }
from __future__ import annotations

import json
import math
import os
import subprocess
import sys
from collections.abc import Callable
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

# 学習率の探索範囲（log10 の値）。範囲は仕様で固定する。
LR_LOG_MIN = -5.0
LR_LOG_MAX = -1.0
# 粗い格子の点数（対数スケールで等間隔）。
GRID_POINTS = 9
# 黄金分割の反復回数（区間幅は 0.618 の反復回数乗に縮む）。
GOLDEN_ITERATIONS = 12
# 黄金分割比の逆数 (sqrt(5) - 1) / 2
GOLDEN_INV = (math.sqrt(5.0) - 1.0) / 2.0
# result.json に残す標準出力の末尾行数。
TAIL_LINES = 200
# 固定するコア番号。
CORE_ID = "0"
# 学習率と seed を入れる置き換え用の記号。
LR_PLACEHOLDER = "{lr}"
SEED_PLACEHOLDER = "{seed}"
# 終了コード: 設定の不備。
EXIT_CONFIG = 2
# 終了コード: 学習出力（最終行の val_loss JSON）が読めない。
EXIT_PARSE = 3
# 終了コード: 学習コマンドを起動できない（taskset や実行ファイルが無い）。
EXIT_SPAWN = 127


# {
#   "責務": "job.json の形式が不正であることを表す例外",
#   "フィールド": {},
#   "補足": ["ValueError を継承する"]
# }
class JobError(ValueError):
    pass


# {
#   "責務": "探索中の試行が失敗し、探索を打ち切ることを表す内部用の例外",
#   "フィールド": {"trial": "失敗した試行の記録（exit_code と stdout_tail を持つ）"},
#   "補足": ["run_job の中だけで捕まえる"]
# }
class TrialFailed(Exception):
    def __init__(self, trial: dict[str, Any]) -> None:
        super().__init__("試行が失敗しました")
        self.trial = trial


# {
#   "責務": "現在時刻を UTC の ISO 8601 文字列（秒単位、末尾 Z）で返す",
#   "処理": ["UTC の現在時刻を取得する", "秒単位の文字列にする"],
#   "引数": {},
#   "戻り値": {"utc": "例: 2026-12-28T01:02:03Z"},
#   "補足": ["開始時刻と終了時刻の記録に使う"]
# }
def utc_now() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


# {
#   "責務": "job.json を読み、command・results_dir・seed の形式を検査する",
#   "処理": ["JSON として読む", "オブジェクトであることを確かめる", "command が空でない文字列の配列か確かめる", "results_dir が空でない文字列か確かめる", "seed が整数か確かめる（bool は除く）"],
#   "引数": {"path": "job.json のパス"},
#   "戻り値": {"job": "検査済みの {command, results_dir, seed}"},
#   "エラー": {"JobError": "読めない、または形式が不正"},
#   "副作用": {},
#   "補足": ["未知のキーは無視しない（キーの綴り違いを見逃さないため、未知のキーは JobError にする）"]
# }
def load_job(path: Path) -> dict[str, Any]:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise JobError(f"job.json を読めません: {error}") from error
    if not isinstance(data, dict):
        raise JobError("job.json のトップレベルはオブジェクトである必要があります")
    allowed = {"command", "results_dir", "seed"}
    unknown = set(data) - allowed
    if unknown:
        raise JobError(f"未知のキーがあります: {sorted(unknown)}")
    command = data.get("command")
    if not isinstance(command, list) or not command:
        raise JobError("command は空でない配列である必要があります")
    if not all(isinstance(arg, str) for arg in command):
        raise JobError("command の要素はすべて文字列である必要があります")
    results_dir = data.get("results_dir")
    if not isinstance(results_dir, str) or not results_dir:
        raise JobError("results_dir は空でない文字列である必要があります")
    seed = data.get("seed")
    if not isinstance(seed, int) or isinstance(seed, bool):
        raise JobError("seed は整数である必要があります")
    return {"command": command, "results_dir": results_dir, "seed": seed}


# {
#   "責務": "command の引数テンプレートに学習率と seed を入れて、実行する argv を作る",
#   "処理": ["各引数の {lr} を学習率の文字列へ置き換える", "各引数の {seed} を seed へ置き換える"],
#   "引数": {"template": "job.json の command", "learning_rate": "学習率", "seed": "seed"},
#   "戻り値": {"argv": "置き換え後の引数の配列"},
#   "副作用": {},
#   "補足": ["学習率は .10g の表記で入れる（結果の再現に使える桁数）"]
# }
def build_argv(template: list[str], learning_rate: float, seed: int) -> list[str]:
    lr_text = format(learning_rate, ".10g")
    return [
        arg.replace(LR_PLACEHOLDER, lr_text).replace(SEED_PLACEHOLDER, str(seed))
        for arg in template
    ]


# {
#   "責務": "標準出力の最終行から val_loss を読む",
#   "処理": ["空でない最終行を取る", "JSON オブジェクトとして読む", "val_loss が有限の数値か確かめる"],
#   "引数": {"stdout": "学習コマンドの標準出力全体"},
#   "戻り値": {"val_loss": "検証損失（float）。読めない時は None", "error": "読めなかった理由。読めた時は None"},
#   "エラー": {"出力が空": "空でない行が無い", "形式不正": "最終行が JSON でない、または val_loss が無い、または有限の数値でない"},
#   "補足": ["bool は数値として受け付けない"]
# }
def parse_val_loss(stdout: str) -> tuple[float | None, str | None]:
    lines = [line for line in stdout.splitlines() if line.strip()]
    if not lines:
        return None, "学習出力が空です"
    try:
        obj = json.loads(lines[-1])
    except json.JSONDecodeError as error:
        return None, f"最終行が JSON ではありません: {error}"
    if not isinstance(obj, dict):
        return None, "最終行は JSON オブジェクトである必要があります"
    value = obj.get("val_loss")
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None, "val_loss が数値ではありません"
    if not math.isfinite(float(value)):
        return None, "val_loss が有限の数値ではありません"
    return float(value), None


# {
#   "責務": "1つの学習率で学習コマンドを1コアに固定して実行し、検証損失を測る",
#   "処理": ["taskset -c 0 の下で argv を実行する", "標準出力の末尾 200 行を残す", "終了コードが 0 以外なら失敗として記録する", "成功時は最終行から val_loss を読む"],
#   "引数": {"command": "job.json の command", "learning_rate": "試す学習率", "seed": "seed"},
#   "戻り値": {"trial": "{learning_rate, exit_code, val_loss, stdout_tail, error}"},
#   "副作用": {"プロセス": "学習コマンドを1つ起動する", "環境変数": "KADOKA_LEARNING_RATE と KADOKA_SEED を子プロセスへ渡す"},
#   "エラー": {"起動失敗": "exit_code を 127 にして記録する", "非0終了": "その終了コードを記録する（負の値は 128+シグナル番号）", "出力形式不正": "exit_code を 3 にして記録する"},
#   "補足": ["握りつぶさず、失敗は trial に残す"]
# }
def run_trial(command: list[str], learning_rate: float, seed: int) -> dict[str, Any]:
    argv = ["taskset", "-c", CORE_ID, *build_argv(command, learning_rate, seed)]
    env = dict(os.environ)
    env["KADOKA_LEARNING_RATE"] = format(learning_rate, ".10g")
    env["KADOKA_SEED"] = str(seed)
    try:
        proc = subprocess.run(argv, capture_output=True, env=env, check=False)
    except OSError as error:
        return {
            "learning_rate": learning_rate,
            "exit_code": EXIT_SPAWN,
            "val_loss": None,
            "stdout_tail": "",
            "error": f"学習コマンドを起動できません: {error}",
        }
    stdout = proc.stdout.decode("utf-8", errors="replace")
    stdout_tail = "\n".join(stdout.splitlines()[-TAIL_LINES:])
    if proc.returncode != 0:
        # 負の値はシグナルで終了したことを表すため、128 + シグナル番号へ変換する。
        exit_code = proc.returncode if proc.returncode > 0 else 128 - proc.returncode
        return {
            "learning_rate": learning_rate,
            "exit_code": exit_code,
            "val_loss": None,
            "stdout_tail": stdout_tail,
            "error": f"学習コマンドが終了コード {exit_code} で失敗しました",
        }
    val_loss, error = parse_val_loss(stdout)
    if error is not None:
        return {
            "learning_rate": learning_rate,
            "exit_code": EXIT_PARSE,
            "val_loss": None,
            "stdout_tail": stdout_tail,
            "error": error,
        }
    return {
        "learning_rate": learning_rate,
        "exit_code": 0,
        "val_loss": val_loss,
        "stdout_tail": stdout_tail,
        "error": None,
    }


# {
#   "責務": "対数スケールの粗い格子と黄金分割で、検証損失が最小の学習率を探す",
#   "処理": ["[1e-5, 1e-1] を 9 点の対数格子で測る", "最小点の両隣を区間にする", "区間の内側2点から黄金分割で GOLDEN_ITERATIONS 回縮める"],
#   "引数": {"evaluate": "学習率 lr を受け取り trial の記録を返す関数"},
#   "戻り値": {"trials": "実行した全試行の記録（実行順）", "failed": "失敗した試行。失敗が無ければ None"},
#   "副作用": {"プロセス": "evaluate を通じて学習コマンドを複数回起動する"},
#   "補足": ["試行の log10_lr を各記録へ入れる", "失敗が出た時点で探索を打ち切る"]
# }
def search_learning_rate(
    evaluate: Callable[[float], dict[str, Any]],
) -> tuple[list[dict[str, Any]], dict[str, Any] | None]:
    trials: list[dict[str, Any]] = []

    def attempt(log10_lr: float) -> dict[str, Any]:
        trial = evaluate(10.0**log10_lr)
        trial["log10_lr"] = log10_lr
        trials.append(trial)
        if trial["exit_code"] != 0:
            raise TrialFailed(trial)
        return trial

    step = (LR_LOG_MAX - LR_LOG_MIN) / (GRID_POINTS - 1)
    grid = [LR_LOG_MIN + index * step for index in range(GRID_POINTS)]
    try:
        grid_trials = [attempt(x) for x in grid]
        # 最小点（同値なら先の点）の両隣を含む区間を黄金分割する。
        best_index = min(
            range(GRID_POINTS), key=lambda i: (grid_trials[i]["val_loss"], i)
        )
        low = grid[max(best_index - 1, 0)]
        high = grid[min(best_index + 1, GRID_POINTS - 1)]
        a, b = low, high
        c = b - GOLDEN_INV * (b - a)
        d = a + GOLDEN_INV * (b - a)
        trial_c = attempt(c)
        trial_d = attempt(d)
        for _ in range(GOLDEN_ITERATIONS):
            if trial_c["val_loss"] < trial_d["val_loss"]:
                # 左の点の方が良い。右端を d へ縮める。
                b = d
                d, trial_d = c, trial_c
                c = b - GOLDEN_INV * (b - a)
                trial_c = attempt(c)
            else:
                # 右の点の方が良い、または同値。左端を c へ縮める。
                a = c
                c, trial_c = d, trial_d
                d = a + GOLDEN_INV * (b - a)
                trial_d = attempt(d)
    except TrialFailed as failure:
        return trials, failure.trial
    return trials, None


# {
#   "責務": "result.json を results_dir に書く",
#   "処理": ["results_dir を作る", "結果の辞書を UTF-8 の JSON として書く"],
#   "引数": {"results_dir": "結果を書くディレクトリ", "result": "result.json の内容"},
#   "戻り値": {"path": "書いた result.json のパス"},
#   "副作用": {"ファイル": "results_dir/result.json を作るか上書きする"},
#   "補足": ["既存の result.json は上書きする（同じジョブの再実行を想定）"]
# }
def write_result(results_dir: Path, result: dict[str, Any]) -> Path:
    results_dir.mkdir(parents=True, exist_ok=True)
    path = results_dir / "result.json"
    path.write_text(
        json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    return path


# {
#   "責務": "job.json を1件実行し、学習率の探索結果を result.json に書いて終了コードを返す",
#   "処理": ["開始時刻を記録する", "job.json を検査する", "command に {lr} があるか確かめる", "学習率を探索する", "最良の試行か失敗を選ぶ", "result.json を書く"],
#   "引数": {"job_path": "job.json のパス"},
#   "戻り値": {"exit_code": "0 は成功。それ以外は失敗（result.json の exit_code と同じ値）"},
#   "副作用": {"ファイル": "results_dir/result.json を書く（job.json が不正な時は書かない）", "プロセス": "学習コマンドを複数回起動する"},
#   "エラー": {"設定不備": "終了コード 2（command に {lr} が無い、results_dir を作れない など）"},
#   "補足": ["失敗時も result.json を書き、標準エラーにも理由を出す", "stdout_tail は成功時は最良の試行、失敗時は失敗した試行の末尾"]
# }
def run_job(job_path: Path) -> int:
    started = utc_now()
    try:
        job = load_job(job_path)
    except JobError as error:
        print(f"ジョブ定義が不正です: {error}", file=sys.stderr)
        return EXIT_CONFIG
    command = job["command"]
    seed = job["seed"]
    results_dir = Path(job["results_dir"])
    base: dict[str, Any] = {"started_utc": started, "command": command, "seed": seed}

    if not any(LR_PLACEHOLDER in arg for arg in command):
        message = "command に {lr} が無いため、学習率を置けません"
        return _finish(results_dir, base, EXIT_CONFIG, "", None, None, [], message)

    trials, failed = search_learning_rate(lambda lr: run_trial(command, lr, seed))
    history = [
        {
            "log10_lr": trial["log10_lr"],
            "learning_rate": trial["learning_rate"],
            "exit_code": trial["exit_code"],
            "validation_loss": trial["val_loss"],
        }
        for trial in trials
    ]
    if failed is not None:
        return _finish(
            results_dir,
            base,
            failed["exit_code"],
            failed["stdout_tail"],
            None,
            None,
            history,
            failed["error"],
        )
    # 同値の時は先に実行した試行を選ぶ（min は最初の最小値を返す）。
    best = min(trials, key=lambda trial: trial["val_loss"])
    return _finish(
        results_dir,
        base,
        0,
        best["stdout_tail"],
        best["learning_rate"],
        best["val_loss"],
        history,
        None,
    )


# {
#   "責務": "実行結果をまとめて result.json に書き、終了コードを返す（内部用）",
#   "処理": ["終了時刻を記録する", "結果の辞書を組み立てる", "result.json を書く", "失敗時は標準エラーに理由を出す"],
#   "引数": {"results_dir": "結果の出力先", "base": "開始時刻・command・seed", "exit_code": "終了コード", "stdout_tail": "標準出力の末尾", "learning_rate": "選んだ学習率（失敗時は None）", "validation_loss": "選んだ検証損失（失敗時は None）", "history": "探索履歴", "error": "失敗理由（成功時は None）"},
#   "戻り値": {"exit_code": "渡された終了コード"},
#   "副作用": {"ファイル": "results_dir/result.json を書く", "標準エラー": "失敗時に理由を出す"},
#   "エラー": {"書き込み失敗": "終了コード 2 を返し、理由を標準エラーに出す"},
#   "補足": ["書き込みに失敗した時は、成功でも必ず非0を返す"]
# }
def _finish(
    results_dir: Path,
    base: dict[str, Any],
    exit_code: int,
    stdout_tail: str,
    learning_rate: float | None,
    validation_loss: float | None,
    history: list[dict[str, Any]],
    error: str | None,
) -> int:
    result = {
        "exit_code": exit_code,
        "started_utc": base["started_utc"],
        "finished_utc": utc_now(),
        "stdout_tail": stdout_tail,
        "command": base["command"],
        "seed": base["seed"],
        "learning_rate": learning_rate,
        "validation_loss": validation_loss,
        "search_history": history,
        "error": error,
    }
    try:
        write_result(results_dir, result)
    except OSError as write_error:
        print(f"result.json を書けません: {write_error}", file=sys.stderr)
        return EXIT_CONFIG
    if error is not None:
        print(f"学習ジョブが失敗しました: {error}", file=sys.stderr)
    return exit_code


# {
#   "責務": "コマンドライン引数を検査して run_job を呼ぶ",
#   "処理": ["引数が job.json 1件か確かめる", "run_job を呼ぶ"],
#   "引数": {"argv": "sys.argv（先頭はスクリプト名）"},
#   "戻り値": {"exit_code": "run_job の終了コード。引数が不正なら 2"},
#   "副作用": {"標準エラー": "引数が不正な時に使い方を出す"},
#   "補足": ["本体は run_heavy_slot.sh がロックを取ってから呼ぶ"]
# }
def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print("使い方: heavy_slot.py <job.json>", file=sys.stderr)
        return EXIT_CONFIG
    return run_job(Path(argv[1]))


if __name__ == "__main__":
    sys.exit(main(sys.argv))
