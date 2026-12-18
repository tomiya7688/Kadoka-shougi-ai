#!/usr/bin/env python3
"""番犬ヌーヌーの統合着手器。縄張り判定・専門モデル・fallback・定跡ポリシーを組み合わせる。

対局ごとに BankenNunuEngine を作り直すか reset を呼び、fallback 使用率を記録します（#202 の分割 7）。
"""

from __future__ import annotations

from typing import Sequence

from banken_nunu_territory import (
    ChoiceResult,
    FamiliarityPolicy,
    MoveSource,
    Observation,
    OpeningTerritory,
    TerritoryDecision,
    TerritoryState,
    TerritoryTracker,
    choose_move,
)


# 縄張り判定と着手選択を一体で行う着手器。
# {
#   "責務": {"BankenNunuEngine": "1 対局の縄張り状態を追い、状態に応じて着手を選ぶ"},
#   "フィールド": {
#     "tracker": "縄張り状態の履歴",
#     "specialist": "専門モデル（None 可）",
#     "fallback": "fallback の着手源（None 可）",
#     "opening": "定跡ポリシー（None 可）",
#     "decisions": "状態の列",
#     "fallback_uses": "fallback を最終着手に使った回数"
#   },
#   "補足": ["縄張りから外れても、盤面の類似だけで定跡へ戻さない"]
# }
class BankenNunuEngine:
    # {
    #   "責務": {"__init__": "縄張りと各着手源を受け取り、対局の状態を空にする"},
    #   "引数": {
    #     "territory": "縄張りの定義",
    #     "specialist": "専門モデル（None 可）",
    #     "fallback": "fallback の着手源（None 可）",
    #     "opening": "定跡ポリシー（None 可）",
    #     "policy": "信頼度のしきい値（省略時は既定）"
    #   }
    # }
    def __init__(
        self,
        territory: OpeningTerritory,
        specialist: MoveSource | None,
        fallback: MoveSource | None,
        opening: MoveSource | None,
        policy: FamiliarityPolicy | None = None,
    ) -> None:
        self._territory = territory
        self._policy = policy or FamiliarityPolicy()
        self.specialist = specialist
        self.fallback = fallback
        self.opening = opening
        self.reset()

    # {
    #   "責務": {"reset": "新しい対局のために、縄張りの履歴と使用回数を空にする"},
    #   "副作用": {"tracker": "作り直す", "fallback_uses": "0 に戻す"}
    # }
    def reset(self) -> None:
        self.tracker = TerritoryTracker(self._territory, self._policy)
        self.fallback_uses = 0

    # {
    #   "責務": {"select": "観測から状態を判定し、状態に応じた着手を選ぶ"},
    #   "処理": ["観測を追跡器に渡して状態を得る", "状態に応じて着手を選ぶ", "fallback を使った時は回数を増やす"],
    #   "引数": {"obs": "1 手後の観測", "legal_moves": "合法手の列"},
    #   "戻り値": {"result": "着手と出所、fallback 使用の記録"},
    #   "エラー": {"ValueError": "合法手が空、または選べる候補が無い時"}
    # }
    def select(self, obs: Observation, legal_moves: Sequence[str]) -> ChoiceResult:
        decision: TerritoryDecision = self.tracker.observe(obs)
        result = choose_move(
            decision,
            obs.position_id,
            obs.route,
            legal_moves,
            self.specialist,
            self.fallback,
            self.opening,
        )
        if result.fallback_used:
            self.fallback_uses += 1
        return result

    # {
    #   "責務": {"fallback_usage_rate": "これまでの着手のうち fallback を使った割合を返す"},
    #   "処理": ["判定の件数を数える", "件数が 0 なら 0.0 を返す", "fallback の回数を件数で割る"],
    #   "戻り値": {"rate": "0 以上 1 以下の割合"}
    # }
    def fallback_usage_rate(self) -> float:
        total = len(self.tracker.history)
        if total == 0:
            return 0.0
        return self.fallback_uses / total

    # {
    #   "責務": {"states": "これまでの状態の列を返す"},
    #   "戻り値": {"states": "TerritoryState の列"}
    # }
    def states(self) -> list[TerritoryState]:
        return [item.state for item in self.tracker.history]
