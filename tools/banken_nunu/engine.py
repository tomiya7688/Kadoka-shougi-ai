#!/usr/bin/env python3
"""番犬ヌーヌーの Full Engine（分割 7、#514）の着手選択部品（ゲーム非依存、標準ライブラリのみ）。

縄張りの状態（TerritoryTracker）に応じて、定跡ポリシー・専門モデル・fallback の着手元を選びます。
合法手は caller が渡します（合法手生成は C++ core の経路で、未接続: #514）。
専門モデル本体（分割 5 の chooser）と縄張り判定の供給元（#508）は、I/F で差し替えます。
将棋の USI 入口は後続で作ります（未実装: #514）。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Protocol, Sequence

from banken_nunu_territory import (
    FamiliarityPolicy,
    Observation,
    OpeningTerritory,
    TerritoryState,
    TerritoryTracker,
)


# 着手元を選ぶ I/F。定跡ポリシー・専門モデル・fallback はこの I/F で差し替える。
# {
#   "責務": {"MoveSource": "局面と合法手から 1 手を選ぶ着手元の共通 I/F を定める"},
#   "メソッド": {"select_move": "局面と合法手を受け取り、合法手の中の 1 手か None を返す"},
#   "補足": ["返した着手が合法手に無い時は、エンジン側で None と同じに扱う"]
# }
class MoveSource(Protocol):
    # {
    #   "責務": {"select_move": "局面に対する着手を 1 つ選ぶ"},
    #   "引数": {"position_id": "現在の局面の識別子", "legal_moves": "合法手の列（着手の文字列）"},
    #   "戻り値": {"move": "選んだ着手。選べない時は None"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None: ...


# 1 手の選択結果。どの着手元が選んだか、比較の候補を記録する。
# {
#   "責務": {"EngineChoice": "1 手の選択結果と、比較に使った候補を保持する"},
#   "フィールド": {
#     "move": "選んだ着手",
#     "source": "選んだ着手元（opening / specialist / fallback）",
#     "state": "縄張りの状態",
#     "compared": "専門モデルと fallback の候補を比較したか",
#     "specialist_candidate": "専門モデルの候補（無ければ None）",
#     "fallback_candidate": "fallback の候補（比較しない時は None）"
#   },
#   "補足": ["fallback_candidate は比較した時だけ値を持つ"]
# }
@dataclass(frozen=True)
class EngineChoice:
    move: str
    source: str
    state: TerritoryState
    compared: bool
    specialist_candidate: str | None
    fallback_candidate: str | None


# 番犬ヌーヌーの着手選択を行う Full Engine。fallback 使用率を記録する。
# {
#   "責務": {"BankenNunuEngine": "縄張りの状態に応じて着手元を選び、fallback の使用を記録する"},
#   "フィールド": {
#     "tracker": "対局中の縄張り状態を追う TerritoryTracker",
#     "opening": "ROUTE で使う定跡ポリシー（無ければ None。未接続: #74）",
#     "specialist": "IN / NEAR で使う専門モデル（未接続: 分割 5 の chooser）",
#     "fallback": "OUT と合法手外の時に使う fallback",
#     "fallback_used": "fallback を選んだ回数",
#     "total_moves": "選んだ手の総数"
#   },
#   "エラー": {"ValueError": "合法手が空の時", "RuntimeError": "着手元が 1 手も選べない時（既定の着手で代用しない）"},
#   "補足": ["MEDIUM の比較の既定は専門モデルの候補（仮の値（#514）。実測で決める）"]
# }
class BankenNunuEngine:
    # {
    #   "責務": {"__init__": "縄張りと着手元を受け取り、統計を 0 で始める"},
    #   "引数": {
    #     "territory": "縄張りの定義",
    #     "specialist": "専門モデル（None 可）",
    #     "fallback": "fallback の着手元（None 可）",
    #     "opening": "定跡ポリシーの着手元（None 可）",
    #     "policy": "信頼度のしきい値（None なら既定値）"
    #   }
    # }
    def __init__(
        self,
        territory: OpeningTerritory,
        specialist: MoveSource | None,
        fallback: MoveSource | None,
        opening: MoveSource | None = None,
        policy: FamiliarityPolicy | None = None,
    ) -> None:
        self.tracker = TerritoryTracker(territory, policy)
        self.specialist = specialist
        self.fallback = fallback
        self.opening = opening
        self.fallback_used = 0
        self.total_moves = 0

    # {
    #   "責務": {"fallback_rate": "選んだ手のうち fallback を使った割合を返す"},
    #   "処理": ["総数が 0 なら 0.0 を返す", "fallback の回数を総数で割る"],
    #   "戻り値": {"rate": "0 以上 1 以下の割合"}
    # }
    @property
    def fallback_rate(self) -> float:
        # まだ手を選んでいない時は 0 とする
        if self.total_moves == 0:
            return 0.0
        return self.fallback_used / self.total_moves

    # {
    #   "責務": {"_legal_or_none": "着手元の返した着手が合法手にあるかを確かめ、無ければ None にする"},
    #   "引数": {"move": "着手元の返した着手（None 可）", "legal": "合法手の集合"},
    #   "戻り値": {"move": "合法手なら着手、それ以外は None"}
    # }
    @staticmethod
    def _legal_or_none(move: str | None, legal: frozenset[str]) -> str | None:
        return move if move is not None and move in legal else None

    # {
    #   "責務": {"choose": "1 手後の観測と合法手から、縄張りの状態に応じて 1 手を選ぶ"},
    #   "処理": [
    #     "合法手が空でないか検査する",
    #     "縄張り判定（TerritoryTracker.observe）を行う",
    #     "ROUTE は定跡ポリシーの候補を使い、無ければ専門モデルを使う",
    #     "IN / NEAR は専門モデルの候補を使い、合法手に無い時は fallback を使う",
    #     "MEDIUM の比較では両方の候補を記録し、既定では専門モデルの候補を選ぶ（仮の値（#514））",
    #     "OUT は fallback を使い、fallback が無い時は失敗にする",
    #     "fallback の使用と総数を数える"
    #   ],
    #   "引数": {"obs": "1 手後の観測", "legal_moves": "合法手の列"},
    #   "戻り値": {"choice": "選んだ着手と比較の記録"},
    #   "エラー": {"ValueError": "合法手が空の時", "RuntimeError": "どの着手元も合法手を返せない時"}
    # }
    def choose(self, obs: Observation, legal_moves: Sequence[str]) -> EngineChoice:
        # 合法手が無い局面は扱えない
        if not legal_moves:
            raise ValueError("legal_moves は 1 つ以上必要です")
        legal = frozenset(legal_moves)
        decision = self.tracker.observe(obs)
        state = decision.state

        # 専門モデルの候補（合法手の中のものだけ）
        specialist_move = None
        if self.specialist is not None and state is not TerritoryState.OUT_OF_TERRITORY:
            specialist_move = self._legal_or_none(self.specialist.select_move(obs.position_id, legal_moves), legal)

        fallback_move = None
        compared = decision.fallback_comparison
        # fallback は OUT の時か、MEDIUM の比較の時、専門モデルの候補が無い時に使う
        if state is TerritoryState.OUT_OF_TERRITORY or compared or specialist_move is None:
            if self.fallback is not None:
                fallback_move = self._legal_or_none(self.fallback.select_move(obs.position_id, legal_moves), legal)

        # ROUTE は定跡ポリシーを先に使う
        if state is TerritoryState.ROUTE and self.opening is not None:
            opening_move = self._legal_or_none(self.opening.select_move(obs.position_id, legal_moves), legal)
            if opening_move is not None:
                return self._record(EngineChoice(opening_move, "opening", state, False, specialist_move, None))

        # MEDIUM の比較: 既定は専門モデルの候補（仮の値（#514）。実測で決める）
        if compared and specialist_move is not None:  # 仮の値（#514）: MEDIUM の既定は専門モデル
            return self._record(
                EngineChoice(specialist_move, "specialist", state, True, specialist_move, fallback_move)
            )
        if compared and fallback_move is not None:
            return self._record(EngineChoice(fallback_move, "fallback", state, True, specialist_move, fallback_move))

        # 専門モデルの候補があり、OUT でない時はそれを使う
        if specialist_move is not None and state is not TerritoryState.OUT_OF_TERRITORY:
            return self._record(EngineChoice(specialist_move, "specialist", state, False, specialist_move, None))

        # 残りは fallback。無ければ既定の着手で代用せず失敗にする
        if fallback_move is not None:
            return self._record(EngineChoice(fallback_move, "fallback", state, False, specialist_move, None))
        raise RuntimeError("どの着手元も合法手を返せませんでした（既定の着手で代用しません）")

    # {
    #   "責務": {"_record": "選んだ結果を統計へ数える"},
    #   "処理": ["総数を 1 増やす", "fallback が選ばれた時は fallback の回数を 1 増やす"],
    #   "引数": {"choice": "選んだ結果"},
    #   "戻り値": {"choice": "同じ結果をそのまま返す"}
    # }
    def _record(self, choice: EngineChoice) -> EngineChoice:
        self.total_moves += 1
        if choice.source == "fallback":
            self.fallback_used += 1
        return choice
