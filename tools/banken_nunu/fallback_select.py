#!/usr/bin/env python3
"""番犬ヌーヌーの着手選択と fallback 境界の判定（ゲーム非依存、標準ライブラリのみ）。

縄張りの状態（TerritoryState）と信頼度の段階（FamiliarityLevel）から、
定跡ポリシー・専門モデル・fallback のどれで着手するかを決めます。
局面と着手は不透明な文字列として扱い、合法手の生成はしません（呼び出し側が与えます）。
分割 7（#202）の選択部分です。C++ への接続や対局の実行は含みません。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Protocol, Sequence

from banken_nunu_territory import FamiliarityLevel, TerritoryState


# fallback を使えない時の失敗。固定の着手で代用せず、失敗として呼び出し側へ返す。
# {
#   "責務": {"FallbackUnavailableError": "OUT_OF_TERRITORY で fallback が合法手を返せない時の失敗を表す"},
#   "補足": ["既定の着手で代用しない（定跡へ戻す目的関数を作らないため）"]
# }
class FallbackUnavailableError(RuntimeError):
    pass


# 着手候補の供給源の I/F。専門モデル・fallback は、この I/F を満たせば差し替えられる。
# {
#   "責務": {"MoveSource": "局面と合法手から着手候補を 1 つ返す供給源の I/F"},
#   "メソッド": {
#     "select_move": "position_id と legal_moves を受け取り、候補の着手（合法手にない候補は None）を返す"
#   },
#   "補足": ["実装は Protocol で表し、継承を強制しない"]
# }
class MoveSource(Protocol):
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None:
        ...


# 着手選択の結果。どの供給源を使ったかと、比較用の候補を記録する。
# {
#   "責務": {"SelectionResult": "選んだ着手と、その由来・比較候補・理由を保持する"},
#   "フィールド": {
#     "move": "選んだ着手（合法手の 1 つ）",
#     "source": "選んだ供給源（opening / specialist / fallback）",
#     "used_fallback": "fallback を使ったかどうか（benchmark の使用率の記録に使う）",
#     "specialist_move": "専門モデルの候補（合法手内。無ければ None）",
#     "fallback_move": "fallback の候補（比較しない時は None）",
#     "reason": "選んだ理由の短い説明"
#   },
#   "補足": ["MEDIUM の比較では両方の候補を記録し、既定では専門モデルを選ぶ"]
# }
@dataclass(frozen=True)
class SelectionResult:
    move: str
    source: str
    used_fallback: bool
    specialist_move: str | None
    fallback_move: str | None
    reason: str


# 合法手に含まれる候補だけを返す。含まれなければ None。
# {
#   "責務": {"_legal_or_none": "候補が合法手に含まれる時だけ候補を返す"},
#   "引数": {
#     "candidate": "供給源が返した候補（None 可）",
#     "legal_set": "合法手の集合"
#   },
#   "戻り値": {"move": "合法な候補、または None"}
# }
def _legal_or_none(candidate: str | None, legal_set: frozenset[str]) -> str | None:
    # 候補が無い、または合法手でない時は使えない
    if candidate is None or candidate not in legal_set:
        return None
    return candidate


# 供給源から候補を得て、合法手に含まれるものだけを返す。
# {
#   "責務": {"_ask": "供給源へ問い合わせ、合法な候補だけを返す"},
#   "引数": {
#     "source": "供給源（None の時は候補無し）",
#     "position_id": "局面の識別子",
#     "legal_set": "合法手の集合",
#     "legal_list": "合法手の列（供給源へ渡す順序）"
#   },
#   "戻り値": {"move": "合法な候補、または None"}
# }
def _ask(source: MoveSource | None, position_id: str, legal_set: frozenset[str], legal_list: Sequence[str]) -> str | None:
    # 供給源が無ければ候補は無い
    if source is None:
        return None
    return _legal_or_none(source.select_move(position_id, legal_list), legal_set)


# 状態と信頼度に応じて着手を選ぶ。定跡へ戻す判定はしない。
# {
#   "責務": {"select_move": "TerritoryState と FamiliarityLevel から、定跡・専門モデル・fallback の順で合法な着手を選ぶ"},
#   "処理": [
#     "合法手が空なら失敗にする",
#     "ROUTE は定跡候補、次に専門モデル、次に fallback の順に使う",
#     "IN_TERRITORY は専門モデル、合法でなければ fallback を使う",
#     "NEAR_TERRITORY は専門モデルを使う。MEDIUM では fallback 候補も記録する。専門モデルが使えなければ fallback を使う",
#     "OUT_OF_TERRITORY は fallback だけを使い、無ければ失敗にする"
#   ],
#   "引数": {
#     "state": "縄張りの状態（TerritoryState）",
#     "level": "信頼度の段階（FamiliarityLevel）",
#     "position_id": "局面の識別子",
#     "legal_moves": "合法手の列（空でないこと）",
#     "opening_move": "定跡ポリシーの候補（ROUTE でのみ使う。無ければ None）",
#     "specialist": "専門モデルの供給源（無ければ None）",
#     "fallback": "fallback の供給源（無ければ None）"
#   },
#   "戻り値": {"result": "選んだ着手と記録（SelectionResult）"},
#   "エラー": {
#     "ValueError": "合法手が空の時",
#     "FallbackUnavailableError": "OUT_OF_TERRITORY で fallback が合法手を返せない時、または fallback 以外に合法な候補が無い時"
#   },
#   "補足": ["同じ入力には同じ結果を返す（供給源が決定的である前提）"]
# }
def select_move(
    state: TerritoryState,
    level: FamiliarityLevel,
    position_id: str,
    legal_moves: Sequence[str],
    opening_move: str | None,
    specialist: MoveSource | None,
    fallback: MoveSource | None,
) -> SelectionResult:
    # 合法手が無い局面では選べない
    if not legal_moves:
        raise ValueError("legal_moves は空であってはなりません")
    legal_list = list(legal_moves)
    legal_set = frozenset(legal_list)
    opening = _legal_or_none(opening_move, legal_set)

    if state == TerritoryState.ROUTE:
        # 定跡候補を優先し、無ければ専門モデル、それも無ければ fallback
        if opening is not None:
            return SelectionResult(opening, "opening", False, None, None, "定跡ポリシーの候補を使う")
        spec = _ask(specialist, position_id, legal_set, legal_list)
        if spec is not None:
            return SelectionResult(spec, "specialist", False, spec, None, "定跡候補が無いので専門モデルを使う")
        fb = _ask(fallback, position_id, legal_set, legal_list)
        if fb is not None:
            return SelectionResult(fb, "fallback", True, None, fb, "定跡候補と専門モデルが無いので fallback を使う")
        raise FallbackUnavailableError("ROUTE で使える候補がありません")

    if state == TerritoryState.IN_TERRITORY:
        # 縄張りの内側は専門モデル。合法でなければ fallback
        spec = _ask(specialist, position_id, legal_set, legal_list)
        if spec is not None:
            return SelectionResult(spec, "specialist", False, spec, None, "縄張りの内側なので専門モデルを使う")
        fb = _ask(fallback, position_id, legal_set, legal_list)
        if fb is not None:
            return SelectionResult(fb, "fallback", True, None, fb, "専門モデルが合法手を返さないので fallback を使う")
        raise FallbackUnavailableError("IN_TERRITORY で使える候補がありません")

    if state == TerritoryState.NEAR_TERRITORY:
        # 近傍は専門モデルを続ける。MEDIUM では fallback 候補も記録する
        spec = _ask(specialist, position_id, legal_set, legal_list)
        fb = None
        if level == FamiliarityLevel.MEDIUM:
            fb = _ask(fallback, position_id, legal_set, legal_list)
        if spec is not None:
            return SelectionResult(spec, "specialist", False, spec, fb, "近傍なので専門モデルを使い、比較候補を記録する")
        if fb is None:
            fb = _ask(fallback, position_id, legal_set, legal_list)
        if fb is not None:
            return SelectionResult(fb, "fallback", True, None, fb, "専門モデルが合法手を返さないので fallback を使う")
        raise FallbackUnavailableError("NEAR_TERRITORY で使える候補がありません")

    # OUT_OF_TERRITORY。専門性を信用しないので fallback だけを使う
    fb = _ask(fallback, position_id, legal_set, legal_list)
    if fb is None:
        raise FallbackUnavailableError("OUT_OF_TERRITORY で fallback が合法手を返しません")
    return SelectionResult(fb, "fallback", True, None, fb, "縄張りの外なので fallback を使う")
