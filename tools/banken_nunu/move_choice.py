#!/usr/bin/env python3
"""番犬ヌーヌーの着手選択（Full Engine の純粋部分、#202 の分割 7、Issue #514）。

縄張りの判定（TerritoryDecision）に応じて、定跡候補（ROUTE）・専門モデル（IN / NEAR）・
fallback（OUT、または専門モデルが合法手を返せない時）から 1 手を選びます。
局面と着手は不透明な文字列として扱い、合法手の生成はしません（caller が合法手を渡します）。
USI 対局の入口は未実装です（依存: 合法手生成の C++ core、#217）。
標準ライブラリのみを使います。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass, field
from typing import Protocol

from banken_nunu_territory import TerritoryDecision, TerritoryState

SOURCE_OPENING = "opening"
SOURCE_SPECIALIST = "specialist"
SOURCE_FALLBACK = "fallback"
MEDIUM_PREFERS = ("specialist", "fallback")
# 既定は専門モデル。MEDIUM の比較で既定をどちらにするかは実測で決める（#514）
DEFAULT_MEDIUM_PREFERS = "specialist"

# fallback を使った理由の区分（#514）。理由別に数えて使用率の内訳を benchmark へ渡すため、文字列で固定する。
# 専門モデルが合法手を返せず fallback へ移った（ROUTE で定跡候補が無い場合を含む）
REASON_SPECIALIST_NO_MOVE = "specialist_no_move"
# 縄張りの外（OUT）のため fallback を使った
REASON_OUT_OF_TERRITORY = "out_of_territory"
# MEDIUM の比較で、優先側が fallback だったため fallback の手を選んだ
REASON_MEDIUM_FALLBACK_PREFERRED = "medium_fallback_preferred"
# MEDIUM の比較で、優先側は専門モデルだが専門モデルが手を返せず fallback の手を選んだ
REASON_MEDIUM_SPECIALIST_NO_MOVE = "medium_specialist_no_move"
FALLBACK_REASONS = (
    REASON_SPECIALIST_NO_MOVE,
    REASON_OUT_OF_TERRITORY,
    REASON_MEDIUM_FALLBACK_PREFERRED,
    REASON_MEDIUM_SPECIALIST_NO_MOVE,
)


# 着手選択の入力の不備（合法手が空、設定が不正、選べる手が無い）を表す例外。
# {
#   "責務": {"EngineError": "着手を選べない時に呼び出し側へ知らせる"},
#   "補足": ["既定の手で代用せず、失敗にする（OUT で fallback が無い時など）"]
# }
class EngineError(RuntimeError):
    pass


# 着手の候補を返す出所の I/F。専門モデル・fallback・定跡候補がこの I/F を実装する。
# {
#   "責務": {"MoveSource": "局面と合法手から 1 手を選ぶ出所の共通 I/F"},
#   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
#   "戻り値": {"move": "選んだ手（候補が無い時は None。合法手に無い手を返してもよい）"}
# }
class MoveSource(Protocol):
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None: ...


# 1 手の選択結果。どの出所の手か、判定、fallback を使ったか、比較の候補、fallback の理由を持つ。
# {
#   "責務": {"MoveChoice": "選んだ手と、その根拠（縄張りの判定・出所・比較の候補・fallback の理由）を保持する"},
#   "フィールド": {
#     "move": "選んだ手",
#     "source": "出所（opening / specialist / fallback）",
#     "decision": "縄張りの判定結果",
#     "fallback_used": "fallback の手を選んだなら True",
#     "comparison": "MEDIUM の比較では (専門モデルの手, fallback の手)、比較が無ければ None",
#     "fallback_reason": "fallback を選んだ理由の区分（FALLBACK_REASONS の値）。fallback を使わなければ None"
#   },
#   "エラー": {"ValueError": "fallback_used と fallback_reason が食い違う時（fallback なのに理由が無い、理由があるのに fallback でない）"},
#   "補足": ["comparison の要素は、合法手に無い・候補が無い時は None", "fallback_reason は #514 の区分で、benchmark の理由別の使用率に使う"]
# }
@dataclass(frozen=True)
class MoveChoice:
    move: str
    source: str
    decision: TerritoryDecision
    fallback_used: bool
    comparison: tuple[str | None, str | None] | None
    fallback_reason: str | None = None

    # {
    #   "責務": {"__post_init__": "fallback_used と fallback_reason の整合を確かめる"},
    #   "処理": ["fallback を使ったのに理由が無ければ失敗にする", "fallback を使わないのに理由があれば失敗にする", "理由が既知の区分か確かめる"],
    #   "エラー": {"ValueError": "食い違う時、または未知の理由の時"}
    # }
    def __post_init__(self) -> None:
        # 理由は fallback を使った時だけ付き、既知の区分でなければならない
        if self.fallback_used != (self.fallback_reason is not None):
            raise ValueError("fallback_used と fallback_reason が食い違います")
        if self.fallback_reason is not None and self.fallback_reason not in FALLBACK_REASONS:
            raise ValueError(f"未知の fallback_reason です: {self.fallback_reason}")


# 合法手に含まれる手だけを返す。含まれなければ None。
# {
#   "責務": {"_legal_or_none": "出所が返した手を合法手と照合する"},
#   "引数": {"move": "出所が返した手（None も可）", "legal_set": "合法手の集合"},
#   "戻り値": {"move": "合法手なら手、そうでなければ None"}
# }
def _legal_or_none(move: str | None, legal_set: frozenset[str]) -> str | None:
    # 候補が無い、または合法手に無い手は採らない
    if move is None or move not in legal_set:
        return None
    return move


# 出所に手を尋ね、合法手に照合した結果を返す。出所が無ければ None。
# {
#   "責務": {"_ask": "出所に 1 手を尋ね、合法手かを確かめる"},
#   "引数": {"source": "尋ねる出所（None なら尋ねない）", "position_id": "局面の識別子", "legal_moves": "合法手の列", "legal_set": "合法手の集合"},
#   "戻り値": {"move": "合法手の手、または None"}
# }
def _ask(source: MoveSource | None, position_id: str, legal_moves: Sequence[str], legal_set: frozenset[str]) -> str | None:
    # 出所が無ければ候補は無い
    if source is None:
        return None
    return _legal_or_none(source.select_move(position_id, legal_moves), legal_set)


# 専門モデルの手を優先し、無ければ fallback の手を選ぶ。どちらも無ければ失敗にする。
# {
#   "責務": {"_specialist_then_fallback": "IN / NEAR と定跡候補なしの ROUTE で、専門モデル・fallback の順に手を選ぶ"},
#   "引数": {"decision": "縄張りの判定結果", "position_id": "局面の識別子", "legal_moves": "合法手の列", "legal_set": "合法手の集合", "specialist": "専門モデル", "fallback": "fallback（無ければ None）"},
#   "戻り値": {"choice": "選んだ手と根拠"},
#   "エラー": {"EngineError": "専門モデルも fallback も合法手を返せない時"}
# }
def _specialist_then_fallback(
    decision: TerritoryDecision,
    position_id: str,
    legal_moves: Sequence[str],
    legal_set: frozenset[str],
    specialist: MoveSource,
    fallback: MoveSource | None,
) -> MoveChoice:
    # 専門モデルが合法手を返せれば、それを採る
    move = _ask(specialist, position_id, legal_moves, legal_set)
    if move is not None:
        return MoveChoice(move, SOURCE_SPECIALIST, decision, False, None)
    # 専門モデルが返せない時は fallback へ移る（理由は専門モデルが手を返せなかったこと）
    move = _ask(fallback, position_id, legal_moves, legal_set)
    if move is None:
        raise EngineError("専門モデルも fallback も合法手を返せませんでした")
    return MoveChoice(move, SOURCE_FALLBACK, decision, True, None, REASON_SPECIALIST_NO_MOVE)


# MEDIUM の比較。両方の候補を記録し、優先する側の手を選ぶ（片方が無ければもう片方）。
# {
#   "責務": {"_compare_medium": "専門モデルと fallback の候補を比べ、優先する側の手を選んで両方を記録する"},
#   "処理": ["両方の候補を合法手で照合する", "優先する側の手を先に試す", "優先する側が無ければ、もう一方を選ぶ"],
#   "引数": {"decision": "縄張りの判定結果", "position_id": "局面の識別子", "legal_moves": "合法手の列", "legal_set": "合法手の集合", "specialist": "専門モデル", "fallback": "fallback（無ければ None）", "medium_prefers": "優先する側（specialist / fallback）"},
#   "戻り値": {"choice": "選んだ手、出所、比較の候補"},
#   "エラー": {"EngineError": "両方の候補が無い時"}
# }
def _compare_medium(
    decision: TerritoryDecision,
    position_id: str,
    legal_moves: Sequence[str],
    legal_set: frozenset[str],
    specialist: MoveSource,
    fallback: MoveSource | None,
    medium_prefers: str,
) -> MoveChoice:
    # 両方の候補を集める（比較の記録にも使う）
    spec_move = _ask(specialist, position_id, legal_moves, legal_set)
    fb_move = _ask(fallback, position_id, legal_moves, legal_set)
    comparison = (spec_move, fb_move)
    # 優先する側から順に試す
    if medium_prefers == "specialist":
        if spec_move is not None:
            return MoveChoice(spec_move, SOURCE_SPECIALIST, decision, False, comparison)
        # 優先側（専門モデル）が手を返せず、fallback の手を選ぶ
        if fb_move is not None:
            return MoveChoice(fb_move, SOURCE_FALLBACK, decision, True, comparison, REASON_MEDIUM_SPECIALIST_NO_MOVE)
    else:
        if fb_move is not None:
            return MoveChoice(fb_move, SOURCE_FALLBACK, decision, True, comparison, REASON_MEDIUM_FALLBACK_PREFERRED)
        if spec_move is not None:
            return MoveChoice(spec_move, SOURCE_SPECIALIST, decision, False, comparison)
    raise EngineError("MEDIUM の比較で、専門モデルも fallback も合法手を返せませんでした")


# 縄張りの判定に応じて 1 手を選ぶ（記憶を持たない純粋な選択）。
# {
#   "責務": {"choose_move": "ROUTE・IN / NEAR・MEDIUM 比較・OUT の規則に従って、合法手から 1 手を選ぶ"},
#   "処理": [
#     "合法手が空なら失敗にする",
#     "ROUTE は定跡候補を先に試し、無ければ専門モデル、次に fallback を使う",
#     "IN / NEAR は専門モデルを使い、合法手が無ければ fallback を使う",
#     "MEDIUM（fallback_comparison）は両方を比べ、優先する側の手を選んで両方を記録する",
#     "OUT は fallback を使い、fallback が無ければ失敗にする"
#   ],
#   "引数": {
#     "decision": "TerritoryTracker の 1 手後の判定",
#     "position_id": "局面の識別子",
#     "legal_moves": "合法手の列",
#     "specialist": "専門モデル",
#     "fallback": "fallback（無ければ None）",
#     "opening": "定跡候補の出所（無ければ None）",
#     "medium_prefers": "MEDIUM の比較で優先する側（specialist / fallback）"
#   },
#   "戻り値": {"choice": "選んだ手と根拠"},
#   "エラー": {"EngineError": "合法手が空、medium_prefers が不正、選べる手が無い時"},
#   "補足": ["既定の手で代用しない", "medium_prefers の既定は専門モデル（実測で決める: #514）"]
# }
def choose_move(
    decision: TerritoryDecision,
    position_id: str,
    legal_moves: Sequence[str],
    *,
    specialist: MoveSource,
    fallback: MoveSource | None = None,
    opening: MoveSource | None = None,
    medium_prefers: str = DEFAULT_MEDIUM_PREFERS,
) -> MoveChoice:
    moves = tuple(legal_moves)
    # 合法手が無い局面では選べない
    if not moves:
        raise EngineError("合法手が空の局面では着手を選べません")
    # 優先側の指定は既知の値だけ
    if medium_prefers not in MEDIUM_PREFERS:
        raise EngineError(f"medium_prefers は {MEDIUM_PREFERS} のいずれかが必要です")
    legal_set = frozenset(moves)
    state = decision.state

    # 正規経路の上では、定跡候補を先に使う
    if state is TerritoryState.ROUTE:
        move = _ask(opening, position_id, moves, legal_set)
        if move is not None:
            return MoveChoice(move, SOURCE_OPENING, decision, False, None)
        return _specialist_then_fallback(decision, position_id, moves, legal_set, specialist, fallback)

    # 縄張りの外では fallback を使い、無ければ失敗にする（既定の手で代用しない）
    if state is TerritoryState.OUT_OF_TERRITORY:
        move = _ask(fallback, position_id, moves, legal_set)
        if move is None:
            raise EngineError("OUT_OF_TERRITORY で fallback が合法手を返しませんでした")
        return MoveChoice(move, SOURCE_FALLBACK, decision, True, None, REASON_OUT_OF_TERRITORY)

    # MEDIUM の比較は両方を記録して優先側を選ぶ
    if decision.fallback_comparison:
        return _compare_medium(decision, position_id, moves, legal_set, specialist, fallback, medium_prefers)

    # IN / NEAR（信頼度が高い）は専門モデルを使う
    return _specialist_then_fallback(decision, position_id, moves, legal_set, specialist, fallback)


# 着手選択の使用状況を数える（fallback の使用率を理由別に記録するため）。
# {
#   "責務": {"MoveStats": "着手の出所ごとの件数を数え、fallback の使用率と理由別の件数を求める"},
#   "フィールド": {
#     "total": "選んだ手の件数",
#     "fallback_count": "fallback の手を選んだ件数",
#     "comparison_count": "MEDIUM の比較を行った件数",
#     "reasons": "fallback の理由（FALLBACK_REASONS の値）ごとの件数。区分が無い理由は数えない"
#   },
#   "補足": ["使用率は benchmark で必ず記録する（分割 9 で使う）", "理由別の件数は #514 の区分で、既定の MEDIUM の選び方を実測で決める材料にする"]
# }
@dataclass
class MoveStats:
    total: int = 0
    fallback_count: int = 0
    comparison_count: int = 0
    reasons: dict[str, int] = field(default_factory=dict)

    # {
    #   "責務": {"record": "1 手の選択結果を件数に加える"},
    #   "引数": {"choice": "選んだ手と根拠"},
    #   "副作用": "件数の各フィールドを更新する（fallback の時は理由別の件数も増やす）"
    # }
    def record(self, choice: MoveChoice) -> None:
        self.total += 1
        if choice.fallback_used:
            self.fallback_count += 1
        if choice.fallback_reason is not None:
            self.reasons[choice.fallback_reason] = self.reasons.get(choice.fallback_reason, 0) + 1
        if choice.comparison is not None:
            self.comparison_count += 1

    # {
    #   "責務": {"fallback_rate": "fallback を使った割合を小数 6 桁で求める"},
    #   "戻り値": {"rate": "0 以上 1 以下の割合。件数が 0 なら 0.0"}
    # }
    def fallback_rate(self) -> float:
        # 件数が無い時は 0 とする
        if self.total == 0:
            return 0.0
        return round(self.fallback_count / self.total, 6)
