"""学習コマンドの時間上限（設定値の読み取り・超過時の打ち切り）。"""

from __future__ import annotations

import math
import os
import subprocess
import time
from typing import Optional

TIME_LIMIT_ENV = "KADOKA_LEARN_TIME_LIMIT_SEC"
# 既定の時間上限（秒）。暫定値、Issue #428 で実測して見直す
DEFAULT_TIME_LIMIT_SEC = 3600.0


# {
#   "責務": {"parse_time_limit": "時間上限の文字列を正の有限な秒数に変換する"},
#   "処理": ["float に変換する", "有限かつ 0 より大きいか検査する"],
#   "引数": {"text": "秒数を表す文字列（例: 600 や 90.5）"},
#   "戻り値": {"seconds": "時間上限（秒、正の有限な実数）"},
#   "エラー": {"ValueError": "数値でない、0 以下、または有限でない値"}
# }
def parse_time_limit(text: str) -> float:
    try:
        seconds = float(text)
    except (TypeError, ValueError) as exc:
        raise ValueError(f"時間上限が数値ではありません: {text!r}") from exc
    if not math.isfinite(seconds) or seconds <= 0:
        raise ValueError(f"時間上限は正の有限な秒数である必要があります: {text!r}")
    return seconds


# {
#   "責務": {"time_limit_from_environ": "環境変数から時間上限を読む。未設定なら既定値を使う"},
#   "処理": ["KADOKA_LEARN_TIME_LIMIT_SEC があればその値を parse_time_limit で検査する", "なければ DEFAULT_TIME_LIMIT_SEC を返す"],
#   "引数": {"environ": "読み取り元の辞書。None なら os.environ"},
#   "戻り値": {"seconds": "時間上限（秒）"},
#   "エラー": {"ValueError": "環境変数の値が不正なとき"}
# }
def time_limit_from_environ(environ: Optional[dict] = None) -> float:
    env = os.environ if environ is None else environ
    if TIME_LIMIT_ENV not in env:
        return DEFAULT_TIME_LIMIT_SEC
    return parse_time_limit(env[TIME_LIMIT_ENV])


# {
#   "責務": {"run_with_time_limit": "学習コマンドを時間上限付きで実行し、超過したら打ち切る"},
#   "処理": [
#     "cmd が空でない文字列の配列か検査する",
#     "subprocess.run で timeout 付きに実行する",
#     "時間を超えたら子プロセスを kill され、timed_out を真にする",
#     "経過秒を計測する"
#   ],
#   "引数": {
#     "cmd": "実行するコマンドと引数の配列（シェルは通さない）",
#     "limit_sec": "時間上限（秒、正の有限な実数）",
#     "environ": "子プロセスに渡す環境変数の辞書。None なら親の環境を引き継ぐ"
#   },
#   "戻り値": {
#     "result": "exit_code（超過時は None）、timed_out（真偽）、elapsed_sec（経過秒）を持つ辞書"
#   },
#   "副作用": {"プロセス": "コマンドを 1 つ起動し、上限を超えたら kill する"},
#   "エラー": {"ValueError": "cmd や limit_sec が不正なとき", "OSError": "コマンドを起動できないとき（呼び出し元へそのまま渡す）"},
#   "補足": ["孫プロセスは kill されない場合がある。学習スクリプトは子を作らない前提で使う"]
# }
def run_with_time_limit(
    cmd: list[str],
    limit_sec: float,
    environ: Optional[dict] = None,
) -> dict:
    if not cmd or not all(isinstance(part, str) and part for part in cmd):
        raise ValueError("cmd は空でない文字列の配列である必要があります")
    limit = parse_time_limit(str(limit_sec))
    started = time.monotonic()
    try:
        completed = subprocess.run(cmd, timeout=limit, env=environ, check=False)
    except subprocess.TimeoutExpired:
        return {
            "exit_code": None,
            "timed_out": True,
            "elapsed_sec": time.monotonic() - started,
        }
    return {
        "exit_code": completed.returncode,
        "timed_out": False,
        "elapsed_sec": time.monotonic() - started,
    }
