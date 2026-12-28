"""Raw・Integrated・Full の設定と着手（#397）。3 モードは同じチェックポイントを使い、探索の寄与を分けて測る。"""

from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any, Callable, Dict, Optional

from .ports import Evaluator, OpeningBook, PositionCore, SearchBudget, SearchResult, SearchStrategy, TimeManager
from .puct import C_PUCT, PuctSearch


# {
#   "責務": {"IntegratedConfig": "Integrated（方策の順序付け・価値の葉評価・浅い探索）の設定"},
#   "フィールド": {"simulations": "1 手の回数、#397", "c_puct": "探索の係数、#397"}
# }
@dataclass(frozen=True)
class IntegratedConfig:
    simulations: int = 64  # 仮の値、#397
    c_puct: float = C_PUCT  # 仮の値、#397

    # {"責務": {"to_dict": "記録用の辞書にする"}, "処理": ["モード名を付ける"], "引数": {}, "戻り値": {"record": "辞書"}}
    def to_dict(self) -> Dict[str, Any]:
        return {"mode": "integrated", **asdict(self)}


# {
#   "責務": {"FullConfig": "Full（探索・時間管理・任意の定跡）の設定"},
#   "フィールド": {"simulations": "回数の上限、#397", "c_puct": "探索の係数、#397", "use_opening_book": "定跡を使うか"}
# }
@dataclass(frozen=True)
class FullConfig:
    simulations: int = 800  # 仮の値、#397
    c_puct: float = C_PUCT  # 仮の値、#397
    use_opening_book: bool = False

    # {"責務": {"to_dict": "記録用の辞書にする"}, "処理": ["モード名を付ける"], "引数": {}, "戻り値": {"record": "辞書"}}
    def to_dict(self) -> Dict[str, Any]:
        return {"mode": "full", **asdict(self)}


# {
#   "責務": {"SimpleTimeManager": "共通の時間管理（#382）が繋がるまでの既定の配分"},
#   "フィールド": {"moves_to_go": "残り手数の見積もり、#397"}
# }
@dataclass(frozen=True)
class SimpleTimeManager:
    moves_to_go: int = 30  # 仮の値、#397

    # {
    #   "責務": {"allocate": "残り時間の割り当てと秒読みを足す"},
    #   "処理": ["remaining / moves_to_go + byoyomi"],
    #   "引数": {"clock": "remaining・byoyomi の秒数（無い鍵は 0）"},
    #   "戻り値": {"seconds": "秒数"}
    # }
    def allocate(self, clock: Dict[str, float]) -> float:
        return clock.get("remaining", 0.0) / self.moves_to_go + clock.get("byoyomi", 0.0)


# {
#   "責務": {"play_integrated": "Integrated で 1 手選ぶ"},
#   "処理": ["設定の回数で探索し、結果の trace にモードを入れる"],
#   "引数": {
#     "core": "PositionCore",
#     "state": "局面の状態",
#     "evaluator": "Evaluator",
#     "config": "IntegratedConfig",
#     "search": "SearchStrategy（省略時は PUCT）",
#     "cancelled": "取消の問い合わせ"
#   },
#   "戻り値": {"result": "SearchResult"}
# }
def play_integrated(
    core: PositionCore,
    state: Any,
    evaluator: Evaluator,
    config: IntegratedConfig = IntegratedConfig(),
    search: Optional[SearchStrategy] = None,
    cancelled: Optional[Callable[[], bool]] = None,
) -> SearchResult:
    strategy = search or PuctSearch(config.c_puct)
    result = strategy.search(core, state, evaluator, SearchBudget(config.simulations, None, cancelled))
    result.trace["mode"] = "integrated"
    return result


# {
#   "責務": {"play_full": "Full で 1 手選ぶ"},
#   "処理": [
#     "定跡が有効で、定跡手が合法ならそれを返す",
#     "そうでなければ時間管理の秒数と回数の上限で探索する"
#   ],
#   "引数": {
#     "core": "PositionCore",
#     "state": "局面の状態",
#     "evaluator": "Evaluator",
#     "clock": "持ち時間の辞書（None は時間の上限なし）",
#     "config": "FullConfig",
#     "search": "SearchStrategy",
#     "time_manager": "TimeManager",
#     "book": "OpeningBook",
#     "cancelled": "取消の問い合わせ"
#   },
#   "戻り値": {"result": "SearchResult"}
# }
def play_full(
    core: PositionCore,
    state: Any,
    evaluator: Evaluator,
    clock: Optional[Dict[str, float]] = None,
    config: FullConfig = FullConfig(),
    search: Optional[SearchStrategy] = None,
    time_manager: Optional[TimeManager] = None,
    book: Optional[OpeningBook] = None,
    cancelled: Optional[Callable[[], bool]] = None,
) -> SearchResult:
    if config.use_opening_book and book is not None and core.outcome(state) is None:
        move = book.lookup(core.sfen(state))
        if move is not None and move in core.legal_moves(state):
            return SearchResult(move, 0.0, {}, "opening_book", {"mode": "full"})
    seconds = None if clock is None else (time_manager or SimpleTimeManager()).allocate(clock)
    strategy = search or PuctSearch(config.c_puct)
    result = strategy.search(core, state, evaluator, SearchBudget(config.simulations, seconds, cancelled))
    result.trace["mode"] = "full"
    return result
