"""泉のクリスタルスライムが他の Issue の実装に繋ぐ口（#397）。

ここには型だけを置く。Core（#217）・共通の時間管理（#382）・定跡（#382）・対局基盤（#205）の実体は未接続。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any, Callable, Dict, List, Optional, Protocol, Sequence, Tuple


# {
#   "責務": {"PositionCore": "合法手・局面の進行・終局を返す Core への口（依存: #217）"},
#   "処理": ["state は Core が持つ不透明な値（千日手の履歴を含んでよい）として扱う"],
#   "引数": {"state": "局面の状態", "move": "USI の指し手"},
#   "戻り値": {
#     "sfen": "state の SFEN",
#     "legal_moves": "USI の一覧",
#     "apply": "指した後の新しい state（元の state は変えない）",
#     "outcome": "終局なら手番側から見た win・draw・loss、続行なら None"
#   }
# }
class PositionCore(Protocol):
    # {"責務": {"sfen": "局面の SFEN を返す口"}, "処理": ["型だけを定義する"], "引数": {"state": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def sfen(self, state: Any) -> str: ...

    # {"責務": {"legal_moves": "合法手を返す口"}, "処理": ["型だけを定義する"], "引数": {"state": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def legal_moves(self, state: Any) -> Sequence[str]: ...

    # {"責務": {"apply": "指した後の状態を返す口"}, "処理": ["型だけを定義する"], "引数": {"state": "型だけの口の引数", "move": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def apply(self, state: Any, move: str) -> Any: ...

    # {"責務": {"outcome": "終局の結果を返す口"}, "処理": ["型だけを定義する"], "引数": {"state": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def outcome(self, state: Any) -> Optional[str]: ...


# {
#   "責務": {"Evaluator": "局面と合法手から方策の事前確率と価値を返す（PolicyValueInference の口）"},
#   "引数": {"sfen": "局面の SFEN", "legal": "合法手の USI 一覧"},
#   "戻り値": {"priors": "legal と同じ順の確率（合計 1）", "value": "手番側から見た -1〜1"}
# }
class Evaluator(Protocol):
    # {"責務": {"evaluate": "事前確率と価値を返す口"}, "処理": ["型だけを定義する"], "引数": {"sfen": "型だけの口の引数", "legal": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def evaluate(self, sfen: str, legal: Sequence[str]) -> Tuple[List[float], float]: ...


# {
#   "責務": {"SearchBudget": "1 手の探索の予算"},
#   "フィールド": {
#     "simulations": "シミュレーション回数の上限",
#     "seconds": "時間の上限（None は無制限）",
#     "cancelled": "取消の問い合わせ（None は取消なし）"
#   }
# }
@dataclass(frozen=True)
class SearchBudget:
    simulations: int
    seconds: Optional[float] = None
    cancelled: Optional[Callable[[], bool]] = None


# {
#   "責務": {"SearchResult": "探索の結果と固有 trace"},
#   "フィールド": {
#     "move": "着手の USI",
#     "value": "手番側から見た根の評価",
#     "visits": "指し手ごとの訪問回数（探索していなければ空）",
#     "stop_reason": "停止理由",
#     "trace": "固有の記録（シミュレーション数・事前確率の最大値など）"
#   }
# }
@dataclass(frozen=True)
class SearchResult:
    move: str
    value: float
    visits: Dict[str, int]
    stop_reason: str
    trace: Dict[str, Any] = field(default_factory=dict)


# {
#   "責務": {"SearchStrategy": "共通の探索器への口（依存: #382）。同梱の基準実装は puct.PuctSearch"},
#   "引数": {"core": "PositionCore", "state": "根の状態", "evaluator": "Evaluator", "budget": "SearchBudget"},
#   "戻り値": {"result": "SearchResult"}
# }
class SearchStrategy(Protocol):
    # {"責務": {"search": "探索する口"}, "処理": ["型だけを定義する"], "引数": {"core": "型だけの口の引数", "state": "型だけの口の引数", "evaluator": "型だけの口の引数", "budget": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def search(self, core: PositionCore, state: Any, evaluator: Evaluator, budget: SearchBudget) -> SearchResult: ...


# {
#   "責務": {"TimeManager": "持ち時間から 1 手の秒数を決める口（依存: #382）"},
#   "引数": {"clock": "remaining・byoyomi などの秒数の辞書"},
#   "戻り値": {"seconds": "この手に使う秒数"}
# }
class TimeManager(Protocol):
    # {"責務": {"allocate": "1 手の秒数を返す口"}, "処理": ["型だけを定義する"], "引数": {"clock": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def allocate(self, clock: Dict[str, float]) -> float: ...


# {
#   "責務": {"OpeningBook": "定跡を引く口（Full の任意機能、依存: #382）"},
#   "引数": {"sfen": "局面の SFEN"},
#   "戻り値": {"move": "定跡手の USI。無ければ None"}
# }
class OpeningBook(Protocol):
    # {"責務": {"lookup": "定跡手を返す口"}, "処理": ["型だけを定義する"], "引数": {"sfen": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def lookup(self, sfen: str) -> Optional[str]: ...


# {
#   "責務": {"MatchRunner": "固定条件の対局を行う共通基盤への口（依存: #205）。先後は同数にする"},
#   "引数": {"candidate": "候補の名前", "opponent": "固定相手の名前", "games": "局数", "seed": "乱数の種"},
#   "戻り値": {"score": "(勝, 分, 負)。候補から見た値"}
# }
class MatchRunner(Protocol):
    # {"責務": {"play": "対局して勝敗を返す口"}, "処理": ["型だけを定義する"], "引数": {"candidate": "型だけの口の引数", "opponent": "型だけの口の引数", "games": "型だけの口の引数", "seed": "型だけの口の引数"}, "戻り値": {"result": "上の責務の値"}}
    def play(self, candidate: str, opponent: str, games: int, seed: int) -> Tuple[int, int, int]: ...
