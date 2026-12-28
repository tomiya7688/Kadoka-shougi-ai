"""合法手の候補から曲の点が最大の手を選ぶ PURE_MUSIC の選択と多手先探索。"""

# {
#   "責務": "候補手の選択と Music Search を提供する（モジュール全体）",
#   "処理": ["候補をキー順に評価する", "点が最大の手を選ぶ"],
#   "引数": "なし",
#   "戻り値": "なし（import して使う）",
#   "エラー": "不正な引数は ValueError",
#   "補足": ["合法手と後続手は将棋 Core 側が渡す", "乱数を使わない"]
# }
from __future__ import annotations

from dataclasses import dataclass
from typing import Callable, Sequence

from music_evaluator import MusicState
from music_sonification import MoveEvent

AGGREGATES = ("expected", "best")


# {
#   "責務": "選択結果",
#   "フィールド": {
#     "move": "選んだ手。選べなければ None",
#     "stop_reason": "completed / budget_exhausted / cancelled / no_legal_moves",
#     "trace": "評価し終えた候補の (キー, 点) をキー順に並べた列", "evaluations": "葉を評価した回数"
#   }
# }
@dataclass(frozen=True)
class Selection:
    move: MoveEvent | None
    stop_reason: str
    trace: tuple[tuple[str, int], ...]
    evaluations: int


# {
#   "責務": "探索の中断を呼び出し元へ伝える内部例外",
#   "フィールド": {"reason": "停止理由"}
# }
class _Stop(Exception):
    # {
    #   "責務": "停止理由を保持する",
    #   "引数": {"reason": "cancelled または budget_exhausted"},
    #   "戻り値": "なし"
    # }
    def __init__(self, reason: str) -> None:
        super().__init__(reason)
        self.reason = reason


# {
#   "責務": "候補手ごとに後続を depth 手まで読み、集約した曲の点が最大の手を選ぶ",
#   "処理": [
#     "候補をキー順に並べ、入力順に依存させない",
#     "自分の手番は最大を取り、相手の手番は expected なら平均、best なら最大を取る",
#     "終局手と後続が空の局面はその時点の曲を評価する",
#     "同点はキーが小さい手を選ぶ",
#     "予算切れと取消は評価し終えた候補の中から選ぶ"
#   ],
#   "引数": {
#     "state": "現在の棋譜の MusicState", "candidates": "現局面の合法手の MoveEvent",
#     "successors": "候補以降の手順 (tuple) を受け取り次の合法手を返す関数。depth が 1 なら不要",
#     "depth": "読む手数（1 以上）", "aggregate": "expected または best",
#     "budget": "葉の評価回数の上限。None は無制限", "should_cancel": "True を返すと中断する関数"
#   },
#   "戻り値": "Selection",
#   "エラー": "引数が不正、キー重複、successors 不足は ValueError"
# }
def select_move(
    state: MusicState,
    candidates: Sequence[MoveEvent],
    successors: Callable[[tuple[MoveEvent, ...]], Sequence[MoveEvent]] | None = None,
    depth: int = 1,
    aggregate: str = "expected",
    budget: int | None = None,
    should_cancel: Callable[[], bool] | None = None,
) -> Selection:
    if type(depth) is not int or depth < 1:
        raise ValueError("depth は 1 以上の整数です")
    if depth > 1 and successors is None:
        raise ValueError("depth が 2 以上なら successors が必要です")
    if aggregate not in AGGREGATES:
        raise ValueError(f"aggregate が不正です: {aggregate!r}")
    ordered = sorted(candidates, key=lambda move: move.key)
    if len({move.key for move in ordered}) != len(ordered):
        raise ValueError("候補のキーが重複しています")
    evaluations = 0

    # {
    #   "責務": "1 手を足した局面の点を再帰的に求める",
    #   "処理": ["末端なら曲を評価する", "それ以外は後続の点を手番に応じて集約する"],
    #   "引数": {"current": "手を足した状態", "line": "候補以降の手順"},
    #   "戻り値": "整数の点",
    #   "エラー": "取消か予算切れは _Stop"
    # }
    def value(current: MusicState, line: tuple[MoveEvent, ...]) -> int:
        nonlocal evaluations
        if should_cancel is not None and should_cancel():
            raise _Stop("cancelled")
        replies: Sequence[MoveEvent] = ()
        if len(line) < depth and line[-1].terminal is None:
            replies = sorted(successors(line), key=lambda move: move.key)
        if not replies:
            if budget is not None and evaluations >= budget:
                raise _Stop("budget_exhausted")
            evaluations += 1
            return current.score().total
        scores = [value(current.append(reply), line + (reply,)) for reply in replies]
        # line の長さが奇数なら次は相手の手番
        if len(line) % 2 == 1 and aggregate == "expected":
            return sum(scores) // len(scores)
        return max(scores)

    best: MoveEvent | None = None
    best_score = -1
    trace = []
    reason = "completed" if ordered else "no_legal_moves"
    for move in ordered:
        try:
            score = value(state.append(move), (move,))
        except _Stop as stop:
            reason = stop.reason
            break
        trace.append((move.key, score))
        if score > best_score:
            best, best_score = move, score
    return Selection(best, reason, tuple(trace), evaluations)
