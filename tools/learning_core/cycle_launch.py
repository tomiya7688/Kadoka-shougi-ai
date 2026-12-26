"""契機の判定結果に従って、学習コマンドを枠の中で起動し、結果を記録する起動経路（Issue #428）。

学習器そのものは選ばない。起動するコマンドは呼び出し元が引数で渡す（AI ごとの選定は LEARNING_PROFILE_V1 の後続）。
"""

from __future__ import annotations

from typing import Any, Dict, List, Mapping, Optional

from .learn_slot import (
    DEFAULT_LOCK_PATH,
    DEFAULT_LOCK_WAIT_SEC,
    append_result,
    core_from_environ,
    run_in_slot,
)
from .time_limit import time_limit_from_environ


# {
#   "責務": {"launch_if_due": "契機の判定が真のときだけ学習コマンドを枠の中で起動し、結果を記録に追記する"},
#   "処理": [
#     "decision の trigger が真でなければ、起動せず記録も書かずに返す",
#     "limit_sec が None なら環境変数から時間上限を読む（未設定は既定値）",
#     "core が None なら環境変数からコア番号を読む（未設定は既定のコア）",
#     "run_in_slot で枠を取り、コアに固定して時間上限付きで実行する",
#     "起動の理由と実行結果を 1 行として record_path に追記する"
#   ],
#   "引数": {
#     "decision": "learning_trigger.should_trigger の戻り値（trigger と reason を持つ辞書）",
#     "cmd": "学習コマンドと引数の配列（シェルは通さない）",
#     "record_path": "起動の記録を追記する JSON 行ファイル",
#     "limit_sec": "時間上限（秒）。None なら KADOKA_LEARN_TIME_LIMIT_SEC、未設定なら既定値（仮の値、#428）",
#     "core": "固定するコア番号。None なら KADOKA_LEARN_CORE、未設定なら既定のコア",
#     "lock_path": "枠のロックファイル",
#     "wait_sec": "枠の取得を待つ秒数（仮の値、#428）",
#     "environ": "環境変数の辞書。None なら os.environ"
#   },
#   "戻り値": {"record": "launched（真偽）、reason、と起動した場合は run_in_slot の結果（exit_code・timed_out・elapsed_sec・core）を持つ辞書"},
#   "副作用": {
#     "プロセス": "trigger が真のとき学習コマンドを 1 件起動する",
#     "ファイル": "trigger が真のとき record_path に 1 行追記する"
#   },
#   "エラー": {
#     "ValueError": "decision に trigger か reason が無い、または cmd・limit_sec・core が不正なとき",
#     "SlotBusyError": "待ち時間内に枠が空かなかったとき（起動も記録もしない）",
#     "OSError": "コマンドを起動できない、または記録へ書けないとき"
#   }
# }
def launch_if_due(
    decision: Mapping[str, Any],
    cmd: List[str],
    record_path: str,
    limit_sec: Optional[float] = None,
    core: Optional[int] = None,
    lock_path: str = DEFAULT_LOCK_PATH,
    wait_sec: float = DEFAULT_LOCK_WAIT_SEC,
    environ: Optional[Dict[str, str]] = None,
) -> Dict[str, Any]:
    if "trigger" not in decision or "reason" not in decision:
        raise ValueError("判定には trigger と reason が必要です")
    if not decision["trigger"]:
        return {"launched": False, "reason": decision["reason"]}
    limit = time_limit_from_environ(environ) if limit_sec is None else limit_sec
    pinned_core = core_from_environ(environ) if core is None else core
    result = run_in_slot(
        cmd,
        limit,
        core=pinned_core,
        lock_path=lock_path,
        wait_sec=wait_sec,
        environ=environ,
    )
    record = {"launched": True, "reason": decision["reason"], **result}
    append_result(record_path, record)
    return record
