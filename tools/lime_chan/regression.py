"""克服済みの失敗を忘れないための回帰集合（Hall of Fame）と、忘却の監視を行う（Issue #310）。"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Mapping

from manifest import DEFAULT_SETTINGS
from schema import transition_status


# {
#   "責務": {"RegressionError": "回帰集合の操作に不備があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"RegressionError": "未登録の失敗を操作したとき、または周期や周期数が不正なとき送出される"}
# }
class RegressionError(ValueError):
    pass


# {
#   "責務": {"RegressionEntry": "回帰集合の 1 件（状態と、再発した回数）を保持する"},
#   "フィールド": {
#     "failure_id": "失敗の ID",
#     "status": "resolved または reopened",
#     "reopen_count": "再発した回数（0 以上）"
#   }
# }
@dataclass
class RegressionEntry:
    failure_id: str
    status: str
    reopen_count: int = 0


# {
#   "責務": {"RegressionSuite": "克服済みの失敗を保持し、再発を検出して状態を遷移させる"},
#   "フィールド": {"_entries": "失敗の ID から RegressionEntry への対応"},
#   "副作用": ["add_resolved と check は内部の状態を変更する"],
#   "補足": ["克服済みの失敗は、集合から消さない（Hall of Fame として残す）"]
# }
class RegressionSuite:
    def __init__(self) -> None:
        self._entries: dict[str, RegressionEntry] = {}

    # {
    #   "責務": {"add_resolved": "克服した失敗を回帰集合へ入れる"},
    #   "処理": ["同じ ID が無いか検査する", "resolved の状態で登録する"],
    #   "引数": {"failure_id": "克服した失敗の ID"},
    #   "戻り値": {},
    #   "副作用": ["回帰集合に 1 件追加する"],
    #   "エラー": {"RegressionError": "同じ ID が既にあるとき"}
    # }
    def add_resolved(self, failure_id: str) -> None:
        if failure_id in self._entries:
            raise RegressionError(f"既に登録されています: {failure_id}")
        self._entries[failure_id] = RegressionEntry(failure_id=failure_id, status=transition_status(None, "pass"))

    # {
    #   "責務": {"check": "回帰の検査結果を受け取り、再発した失敗を reopened にする"},
    #   "処理": [
    #     "結果に含まれる ID が登録済みか検査する",
    #     "resolved または reopened の失敗が誤った（False）なら fail として遷移させ、再発回数を増やす",
    #     "reopened の失敗が正しい（True）なら pass として resolved に戻す"
    #   ],
    #   "引数": {"results": "失敗の ID から、今の版が正しく指せたかの真偽への対応"},
    #   "戻り値": {"reopened": "今回の検査で新たに再発した失敗の ID の一覧（整列済み）"},
    #   "副作用": ["状態と再発回数を更新する"],
    #   "エラー": {"RegressionError": "登録されていない ID が含まれるとき"}
    # }
    def check(self, results: Mapping[str, bool]) -> list[str]:
        unknown = [failure_id for failure_id in results if failure_id not in self._entries]
        if unknown:
            raise RegressionError(f"回帰集合に無い失敗です: {sorted(unknown)}")
        reopened: list[str] = []
        for failure_id, correct in results.items():
            entry = self._entries[failure_id]
            if correct:
                entry.status = transition_status(entry.status, "pass") if entry.status == "reopened" else entry.status
                continue
            before = entry.status
            entry.status = transition_status(entry.status, "fail")
            if before == "resolved" and entry.status == "reopened":
                entry.reopen_count += 1
                reopened.append(failure_id)
        return sorted(reopened)

    # {
    #   "責務": {"status": "失敗の今の状態を返す"},
    #   "処理": ["登録されているか検査する", "状態を返す"],
    #   "引数": {"failure_id": "失敗の ID"},
    #   "戻り値": {"status": "resolved または reopened"},
    #   "エラー": {"RegressionError": "登録されていないとき"}
    # }
    def status(self, failure_id: str) -> str:
        if failure_id not in self._entries:
            raise RegressionError(f"回帰集合に無い失敗です: {failure_id}")
        return self._entries[failure_id].status

    # {
    #   "責務": {"hall_of_fame": "回帰集合の全 ID を整列して返す"},
    #   "処理": ["ID を整列する"],
    #   "戻り値": {"ids": "失敗の ID の一覧"}
    # }
    def hall_of_fame(self) -> list[str]:
        return sorted(self._entries)

    # {
    #   "責務": {"sampling_weights": "回帰集合の各失敗を、再生で選ぶ重みにする（再発したものほど重い）"},
    #   "処理": ["各失敗の重みを 1 + 再発回数とする", "克服済みの失敗も 0 にしない"],
    #   "戻り値": {"weights": "失敗の ID から重みへの辞書"},
    #   "補足": ["忘却しやすい失敗を、通常の再生と混ぜて多く見せるための重み"]
    # }
    def sampling_weights(self) -> dict[str, float]:
        return {failure_id: 1.0 + entry.reopen_count for failure_id, entry in self._entries.items()}


# {
#   "責務": {"benchmark_due": "全体の定期ベンチマークを今の周期で行うかを返す"},
#   "処理": ["周期の数が 1 以上か検査する", "周期の倍数で、0 より大きいときに真にする"],
#   "引数": {"cycle": "今の周期（0 以上の整数）", "period": "ベンチマークの周期（省略時は DEFAULT_SETTINGS）"},
#   "戻り値": {"due": "行うなら True"},
#   "エラー": {"RegressionError": "周期が負、または周期の数が 1 未満のとき"}
# }
def benchmark_due(cycle: int, period: int | None = None) -> bool:
    every = DEFAULT_SETTINGS["benchmark_period"] if period is None else period
    if every < 1 or cycle < 0:
        raise RegressionError("周期は 0 以上、周期の数は 1 以上で指定してください")
    return cycle > 0 and cycle % every == 0
