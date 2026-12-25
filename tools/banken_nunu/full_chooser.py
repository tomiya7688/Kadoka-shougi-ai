#!/usr/bin/env python3
"""番犬ヌーヌーの USI 対局の着手選択（Full Engine と fallback の接続点、Issue #514）。

USI 入口（usi_entry.BankenUsiSession）の chooser として差し込む関数です。
局面ごとの縄張りの判定（decision_of）を受け、move_choice.choose_move で専門モデル・fallback・定跡候補から 1 手を選びます。
選べない時（OUT で fallback が無い、候補がすべて合法でない など）は None を返し、USI 入口が投了します。
縄張りの判定の入力（anchor からの距離・学習データの visit 回数）の供給は未実装です（#508、#202）。
標準ライブラリのみを使います。
"""

from __future__ import annotations

from collections.abc import Callable
from typing import Optional

from banken_nunu_territory import TerritoryDecision
from legal_moves import LegalPosition
from move_choice import (
    DEFAULT_MEDIUM_PREFERS,
    MEDIUM_PREFERS,
    EngineError,
    MoveChoice,
    MoveSource,
    MoveStats,
    choose_move,
)

# 局面から縄張りの判定を得る関数。局面の合法手の情報を受け、判定を返す。
DecisionProvider = Callable[[LegalPosition], TerritoryDecision]


# 対局中の着手選択を束ねる chooser。USI 入口の chooser として呼ばれる。
# {
#   "責務": {"FullEngineChooser": "縄張りの判定と専門モデル・fallback・定跡候補から、局面ごとに 1 手を選ぶ"},
#   "フィールド": {
#     "decision_of": "局面から縄張りの判定を得る関数（未実装の供給元を caller が渡す）",
#     "specialist": "専門モデル（MoveSource）",
#     "fallback": "fallback（無ければ None）",
#     "opening": "定跡候補（ROUTE 用、無ければ None）",
#     "medium_prefers": "MEDIUM の比較で優先する側（specialist / fallback）",
#     "stats": "選んだ手の出所と fallback の使用の集計（benchmark の入力）"
#   },
#   "補足": ["既定の手で代用しない。選べない時は None を返して投了させる", "medium_prefers の既定は専門モデル（仮の値、実測は #514）"]
# }
class FullEngineChooser:
    # {
    #   "責務": {"__init__": "判定の供給元と出所を受け取り、集計を空にする"},
    #   "引数": {
    #     "decision_of": "局面から縄張りの判定を得る関数",
    #     "specialist": "専門モデル",
    #     "fallback": "fallback（無ければ None）",
    #     "opening": "定跡候補（無ければ None）",
    #     "medium_prefers": "MEDIUM の比較で優先する側"
    #   },
    #   "戻り値": [],
    #   "エラー": {"ValueError": "medium_prefers が既知の値でない時"}
    # }
    def __init__(
        self,
        decision_of: DecisionProvider,
        specialist: MoveSource,
        fallback: MoveSource | None = None,
        opening: MoveSource | None = None,
        medium_prefers: str = DEFAULT_MEDIUM_PREFERS,
    ) -> None:
        # 既知の優先側だけを許す（不正な値で対局中に失敗させない）
        if medium_prefers not in MEDIUM_PREFERS:
            raise ValueError(f"medium_prefers は {MEDIUM_PREFERS} のいずれかが必要です")
        self.decision_of = decision_of
        self.specialist = specialist
        self.fallback = fallback
        self.opening = opening
        self.medium_prefers = medium_prefers
        self.stats = MoveStats()

    # {
    #   "責務": {"__call__": "局面の判定から 1 手を選び、USI 入口へ返す"},
    #   "処理": [
    #     "decision_of で局面の縄張りの判定を得る",
    #     "choose_move で手を選ぶ",
    #     "選べたら集計に加えて手を返す",
    #     "EngineError（選べない）なら None を返す"
    #   ],
    #   "引数": {"position": "USI 入口が渡す合法手つきの局面"},
    #   "戻り値": {"move": "選んだ USI の手（選べない時は None）"},
    #   "副作用": {"stats": "選べた時だけ件数を増やす"},
    #   "エラー": {"その他の例外": "decision_of や出所の想定外の失敗は握りつぶさず呼び出し側へ送る"}
    # }
    def __call__(self, position: LegalPosition) -> Optional[str]:
        decision = self.decision_of(position)
        try:
            choice: MoveChoice = choose_move(
                decision,
                position.sfen,
                position.moves,
                specialist=self.specialist,
                fallback=self.fallback,
                opening=self.opening,
                medium_prefers=self.medium_prefers,
            )
        except EngineError:
            return None
        self.stats.record(choice)
        return choice.move
