"""学習コマンドを1件ずつ、指定の1コアに固定して実行する枠（排他ロック・コア固定・時間上限・結果記録）。

同時に動くのは1件だけにする。ロックは flock(2) で取り、枠の取得に失敗したら待ってから諦める。
"""

from __future__ import annotations

import fcntl
import json
import os
import tempfile
import time
from pathlib import Path
from typing import Any, Dict, List, Optional

from .time_limit import run_with_time_limit

LOCK_ENV = "KADOKA_LEARN_LOCK"
CORE_ENV = "KADOKA_LEARN_CORE"
# 学習の枠の既定のロックファイル。全学習で同じ場所を使い、同時に1件だけにする
DEFAULT_LOCK_PATH = os.path.join(tempfile.gettempdir(), "kadoka-learn-slot.lock")
# 既定のコア番号。1 コア指定（Issue #428）
DEFAULT_CORE = 0
# 既定の nice 値。学習を最も低い優先度で動かす（Issue #428）
NICE_LEVEL = 19
# 枠の取得を待つ秒数の既定値。仮の値、Issue #428 で実測して決める
DEFAULT_LOCK_WAIT_SEC = 600.0
# 枠の取得を試す間隔（秒）。ロック待ちの確認に使う
LOCK_POLL_SEC = 0.5


class SlotBusyError(RuntimeError):
    """枠の取得を待ち時間内にできなかったことを表す例外。"""


# {
#   "責務": {"core_from_environ": "環境変数からコア番号を読む。未設定なら既定のコアを使う"},
#   "処理": ["KADOKA_LEARN_CORE があれば int に変換して検査する", "なければ DEFAULT_CORE を返す"],
#   "引数": {"environ": "読み取り元の辞書。None なら os.environ"},
#   "戻り値": {"core": "コア番号（0 以上の整数）"},
#   "エラー": {"ValueError": "数値でない、または 0 未満のとき"}
# }
def core_from_environ(environ: Optional[Dict[str, str]] = None) -> int:
    env = os.environ if environ is None else environ
    if CORE_ENV not in env:
        return DEFAULT_CORE
    try:
        core = int(env[CORE_ENV])
    except ValueError as exc:
        raise ValueError(f"コア番号が整数ではありません: {env[CORE_ENV]!r}") from exc
    if core < 0:
        raise ValueError(f"コア番号は 0 以上である必要があります: {core!r}")
    return core


# {
#   "責務": {"build_pinned_command": "学習コマンドを、コア固定と低い優先度で包んだ引数の配列にする"},
#   "処理": ["core が 0 以上の整数か検査する", "cmd が空でない文字列の配列か検査する", "taskset -c と nice -n を前に付ける"],
#   "引数": {"core": "固定するコア番号", "cmd": "学習コマンドと引数の配列（シェルは通さない）"},
#   "戻り値": {"argv": "taskset と nice を付けた実行用の配列"},
#   "エラー": {"ValueError": "core や cmd が不正なとき"}
# }
def build_pinned_command(core: int, cmd: List[str]) -> List[str]:
    if not isinstance(core, int) or isinstance(core, bool) or core < 0:
        raise ValueError(f"コア番号は 0 以上の整数である必要があります: {core!r}")
    if not cmd or not all(isinstance(part, str) and part for part in cmd):
        raise ValueError("cmd は空でない文字列の配列である必要があります")
    return ["taskset", "-c", str(core), "nice", "-n", str(NICE_LEVEL), *cmd]


# {
#   "責務": {"acquire_slot": "学習の枠（排他ロック）を取得する。取れるまで待ち、待ち時間を過ぎたら諦める"},
#   "処理": [
#     "ロックファイルを作成して開く（親ディレクトリも作る）",
#     "flock(LOCK_EX | LOCK_NB) を試し、失敗したら LOCK_POLL_SEC 待って再試行する",
#     "待ち時間を過ぎたら開いたファイルを閉じて SlotBusyError にする"
#   ],
#   "引数": {"lock_path": "ロックファイルの場所", "wait_sec": "取得を待つ秒数（0 なら待たない）"},
#   "戻り値": {"handle": "取得したロックのファイル（閉じると解放される）"},
#   "副作用": {"ファイル": "ロックファイルを作成する", "ロック": "flock を保持する"},
#   "エラー": {"SlotBusyError": "待ち時間内に枠が空かなかったとき"}
# }
def acquire_slot(lock_path: str, wait_sec: float) -> Any:
    if wait_sec < 0:
        raise ValueError("待ち時間は 0 以上である必要があります")
    Path(lock_path).parent.mkdir(parents=True, exist_ok=True)
    handle = open(lock_path, "a+")
    deadline = time.monotonic() + wait_sec
    while True:
        try:
            fcntl.flock(handle.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            return handle
        except OSError:
            if time.monotonic() >= deadline:
                handle.close()
                raise SlotBusyError(
                    f"学習の枠を {wait_sec} 秒待っても取得できませんでした: {lock_path}"
                )
            time.sleep(LOCK_POLL_SEC)


# {
#   "責務": {"release_slot": "取得した学習の枠を解放する"},
#   "処理": ["flock を解除する", "ファイルを閉じる"],
#   "引数": {"handle": "acquire_slot が返したファイル"},
#   "戻り値": {},
#   "副作用": {"ロック": "flock を解除する"}
# }
def release_slot(handle: Any) -> None:
    try:
        fcntl.flock(handle.fileno(), fcntl.LOCK_UN)
    finally:
        handle.close()


# {
#   "責務": {"run_in_slot": "学習コマンドを、枠を取ってから1コアに固定して時間上限付きで実行し、結果を返す"},
#   "処理": [
#     "acquire_slot で枠を取る",
#     "build_pinned_command でコア固定のコマンドにする",
#     "run_with_time_limit で時間上限付きに実行する",
#     "finally で枠を解放する",
#     "実行の結果に core・lock_path を足して返す"
#   ],
#   "引数": {
#     "cmd": "学習コマンドと引数の配列",
#     "limit_sec": "時間上限（秒、正の有限な実数）",
#     "core": "固定するコア番号",
#     "lock_path": "ロックファイルの場所",
#     "wait_sec": "枠の取得を待つ秒数",
#     "environ": "子プロセスに渡す環境変数。None なら親を引き継ぐ"
#   },
#   "戻り値": {"result": "exit_code、timed_out、elapsed_sec、core、lock_path を持つ辞書"},
#   "副作用": {"プロセス": "学習コマンドを1つ起動する", "ファイル": "ロックファイルを作成する"},
#   "エラー": {"SlotBusyError": "枠を待ち時間内に取れなかったとき", "ValueError": "入力が不正なとき", "OSError": "コマンドを起動できないとき"},
#   "補足": ["超過時は直接の子（taskset）を kill する。孫プロセスは残る場合があるため、学習スクリプトは子を作らない前提"]
# }
def run_in_slot(
    cmd: List[str],
    limit_sec: float,
    core: int = DEFAULT_CORE,
    lock_path: str = DEFAULT_LOCK_PATH,
    wait_sec: float = DEFAULT_LOCK_WAIT_SEC,
    environ: Optional[Dict[str, str]] = None,
) -> Dict[str, Any]:
    argv = build_pinned_command(core, cmd)
    handle = acquire_slot(lock_path, wait_sec)
    try:
        result = run_with_time_limit(argv, limit_sec, environ=environ)
    finally:
        release_slot(handle)
    result["core"] = core
    result["lock_path"] = lock_path
    return result


# {
#   "責務": {"append_result": "1 件の実行結果を JSON 行として記録ファイルに追記する"},
#   "処理": ["親ディレクトリを作る", "結果を 1 行の JSON にして末尾に追記する"],
#   "引数": {"record_path": "記録ファイルの場所", "result": "run_in_slot の戻り値"},
#   "戻り値": {},
#   "副作用": {"ファイル": "記録ファイルに 1 行追記する"},
#   "エラー": {"OSError": "書き込みに失敗したとき"}
# }
def append_result(record_path: str, result: Dict[str, Any]) -> None:
    Path(record_path).parent.mkdir(parents=True, exist_ok=True)
    line = json.dumps(result, ensure_ascii=False, sort_keys=True)
    with open(record_path, "a", encoding="utf-8") as fp:
        fp.write(line + "\n")
