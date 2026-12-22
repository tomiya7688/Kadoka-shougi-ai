#!/usr/bin/env python3
"""番犬ヌーヌーの着手選択（Full Engine・fallback 統合、#202 の分割 7）。

縄張りの状態（TerritoryTracker の判定）に応じて、定跡（ROUTE）・専門モデル（IN / NEAR）・
fallback（OUT、または専門モデルが非合法手を返した時）から着手を選びます。
局面と着手は不透明な文字列として扱い、合法手の生成はしません（caller が合法手を渡します）。
開始局面の手列（anchor への経路）は `start_moves_for_job` で作り、runner へ渡します。
標準ライブラリのみを使います。
"""

from __future__ import annotations

import math
import random
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass, field
from typing import Protocol

from anchor_selfplay import BranchProfile, GenerationJob
from banken_nunu_territory import (
    FamiliarityPolicy,
    Observation,
    OpeningTerritory,
    TerritoryDecision,
    TerritoryState,
    TerritoryTracker,
)

SOURCE_OPENING = "opening"
SOURCE_SPECIALIST = "specialist"
SOURCE_FALLBACK = "fallback"
MEDIUM_PREFERS = ("specialist", "fallback")
DEFAULT_MEDIUM_PREFERS = "specialist"


class EngineError(RuntimeError):
    pass


class MoveSource(Protocol):
    # {
    #   "責務": {"select_move": "局面と合法手から 1 手を選ぶ（候補が無い時は None）"},
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "選んだ手（合法手に無い時は None を返してよい）"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None: ...


# 1 手の選択結果。どの出所の手か、判定、fallback を使ったか、比較の候補を持つ。
# {
#   "責務": {"MoveChoice": "選んだ手と、その根拠（縄張りの判定・出所・比較の候補）を保持する"},
#   "フィールド": {
#     "move": "選んだ手",
#     "source": "出所（opening / specialist / fallback）",
#     "decision": "縄張りの判定結果",
#     "fallback_used": "fallback の手を選んだなら True",
#     "comparison": "MEDIUM の比較では (専門モデルの手, fallback の手)、比較が無ければ None"
#   },
#   "補足": ["comparison の要素は、合法手に無い・候補が無い時は None"]
# }
@dataclass(frozen=True)
class MoveChoice:
    move: str
    source: str
    decision: TerritoryDecision
    fallback_used: bool
    comparison: tuple[str | None, str | None] | None


# 合法手に含まれる手だけを返す。
# {
#   "責務": {"_legal_or_none": "候補の手が合法手に含まれる時だけ返す"},
#   "引数": {"move": "候補の手（None 可）", "legal_set": "合法手の集合"},
#   "戻り値": {"move": "合法なら候補、そうでなければ None"}
# }
def _legal_or_none(move: str | None, legal_set: frozenset[str]) -> str | None:
    if move is not None and move in legal_set:
        return move
    return None


# 縄張りの判定に従って 1 手を選ぶ。
# {
#   "責務": {"choose_move": "TerritoryState に応じて定跡・専門モデル・fallback から合法な 1 手を選ぶ"},
#   "処理": [
#     "合法手が空なら拒否する",
#     "tracker.observe で判定する（逸脱後の ROUTE 禁止もここで守られる）",
#     "ROUTE は定跡、無ければ専門モデル、無ければ fallback の順に選ぶ",
#     "OUT は fallback だけを使い、無ければ失敗する",
#     "IN / NEAR は専門モデルを使い、非合法なら fallback にする",
#     "MEDIUM（fallback_comparison）は両方の候補を求め、medium_prefers の側を選ぶ（その側が無ければ反対側）"
#   ],
#   "引数": {
#     "tracker": "対局中の縄張り追跡（1 局ごとに作る）",
#     "obs": "1 手後の観測",
#     "legal_moves": "合法手の列（空は不可）",
#     "specialist": "専門モデルの MoveSource",
#     "fallback": "fallback の MoveSource（無ければ None）",
#     "opening": "定跡の MoveSource（ROUTE 用、無ければ None）",
#     "medium_prefers": "MEDIUM の比較で選ぶ側（specialist か fallback）"
#   },
#   "戻り値": {"choice": "選んだ手と根拠（MoveChoice）"},
#   "エラー": {
#     "ValueError": "合法手が空、または medium_prefers が不正な時",
#     "EngineError": "どの出所からも合法手が得られない時（既定の着手で代用しない）",
#     "RuntimeError": "tracker の不変条件（逸脱後の ROUTE）に違反した時"
#   },
#   "補足": ["合法手の生成と終局の判定は caller の仕事"]
# }
def choose_move(
    tracker: TerritoryTracker,
    obs: Observation,
    legal_moves: Sequence[str],
    specialist: MoveSource,
    fallback: MoveSource | None,
    opening: MoveSource | None = None,
    medium_prefers: str = DEFAULT_MEDIUM_PREFERS,
) -> MoveChoice:
    legal = tuple(legal_moves)
    if not legal:
        raise ValueError("合法手が空です")
    if medium_prefers not in MEDIUM_PREFERS:
        raise ValueError("medium_prefers は specialist か fallback が必要です")
    legal_set = frozenset(legal)
    decision = tracker.observe(obs)

    def ask(source: MoveSource | None) -> str | None:
        # 出所が無い時、または非合法手を返した時は None にする
        if source is None:
            return None
        return _legal_or_none(source.select_move(obs.position_id, legal), legal_set)

    if decision.state is TerritoryState.ROUTE:
        move = ask(opening)
        if move is not None:
            return MoveChoice(move, SOURCE_OPENING, decision, False, None)
        move = ask(specialist)
        if move is not None:
            return MoveChoice(move, SOURCE_SPECIALIST, decision, False, None)
        move = ask(fallback)
        if move is not None:
            return MoveChoice(move, SOURCE_FALLBACK, decision, True, None)
        raise EngineError("ROUTE で合法手が得られません")

    if decision.state is TerritoryState.OUT_OF_TERRITORY:
        move = ask(fallback)
        if move is None:
            raise EngineError("OUT で fallback の合法手が得られません")
        return MoveChoice(move, SOURCE_FALLBACK, decision, True, None)

    # IN_TERRITORY / NEAR_TERRITORY
    specialist_move = ask(specialist)
    if decision.fallback_comparison:
        fallback_move = ask(fallback)
        comparison = (specialist_move, fallback_move)
        prefer_specialist = medium_prefers == "specialist"
        if prefer_specialist and specialist_move is not None:
            return MoveChoice(specialist_move, SOURCE_SPECIALIST, decision, False, comparison)
        if not prefer_specialist and fallback_move is not None:
            return MoveChoice(fallback_move, SOURCE_FALLBACK, decision, True, comparison)
        if specialist_move is not None:
            return MoveChoice(specialist_move, SOURCE_SPECIALIST, decision, False, comparison)
        if fallback_move is not None:
            return MoveChoice(fallback_move, SOURCE_FALLBACK, decision, True, comparison)
        raise EngineError("MEDIUM で合法手が得られません")
    if specialist_move is not None:
        return MoveChoice(specialist_move, SOURCE_SPECIALIST, decision, False, None)
    move = ask(fallback)
    if move is None:
        raise EngineError("専門モデルと fallback のどちらからも合法手が得られません")
    return MoveChoice(move, SOURCE_FALLBACK, decision, True, None)


# 手の得点から、探索の揺らぎ（BranchProfile の top-k と root_randomization）を反映して 1 手を選ぶ。
# {
#   "責務": {"select_with_profile": "得点の上位 top_k 手から、profile の揺らぎに従って 1 手を決定的に選ぶ"},
#   "処理": [
#     "得点が空・有限でない値を拒否する",
#     "得点の高い順（同点は手の文字列の昇順）に並べ、上位 top_k 手を取る",
#     "揺らぎが 0 か候補が 1 手なら最上位を返す",
#     "seed と局面から作る乱数で root_randomization の確率で 2 位以下の候補から選ぶ"
#   ],
#   "引数": {
#     "scores": "手から得点への対応（合法手だけを含む）",
#     "position_id": "局面の識別子（乱数の入力に使う）",
#     "profile": "探索の揺らぎ（学習時は既定、評価時は evaluation_profile）"
#   },
#   "戻り値": {"move": "選んだ手"},
#   "エラー": {"ValueError": "得点が空、または有限でない時"},
#   "補足": ["同じ入力には同じ手を返す（seed を変えると分岐が変わる）"]
# }
def select_with_profile(scores: Mapping[str, float], position_id: str, profile: BranchProfile) -> str:
    if not scores:
        raise ValueError("得点が空です")
    if any(not math.isfinite(value) for value in scores.values()):
        raise ValueError("得点は有限の値が必要です")
    ranked = sorted(scores.items(), key=lambda item: (-item[1], item[0]))
    top = [move for move, _ in ranked[: profile.top_k]]
    if profile.root_randomization <= 0.0 or len(top) == 1:
        return top[0]
    rng = random.Random(f"{profile.seed}:{position_id}")
    if rng.random() < profile.root_randomization:
        return rng.choice(top[1:])
    return top[0]


# 専門モデルの得点関数に探索の揺らぎを付けた MoveSource。
# {
#   "責務": {"ProfiledSpecialist": "得点関数の結果を合法手に絞り、select_with_profile で 1 手を選ぶ MoveSource"},
#   "フィールド": {
#     "scorer": "局面と合法手から手の得点を返す関数",
#     "profile": "探索の揺らぎ"
#   },
#   "補足": ["得点関数が合法手の無い得点しか返さない時は None を返す"]
# }
class ProfiledSpecialist:
    # {
    #   "責務": {"__init__": "得点関数と揺らぎを受け取る"},
    #   "引数": {
    #     "scorer": "局面と合法手から手の得点を返す関数",
    #     "profile": "探索の揺らぎ"
    #   }
    # }
    def __init__(
        self,
        scorer: Callable[[str, Sequence[str]], Mapping[str, float]],
        profile: BranchProfile,
    ) -> None:
        self.scorer = scorer
        self.profile = profile

    # {
    #   "責務": {"select_move": "合法手に絞った得点から揺らぎを付けて 1 手を選ぶ"},
    #   "処理": ["得点関数を呼ぶ", "合法手に含まれる得点だけを残す", "select_with_profile で選ぶ"],
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "選んだ手（合法な得点が無ければ None）"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None:
        legal_set = frozenset(legal_moves)
        scores = {move: value for move, value in self.scorer(position_id, tuple(legal_moves)).items() if move in legal_set}
        if not scores:
            return None
        return select_with_profile(scores, position_id, self.profile)


# 対局中の手の出所の集計（fallback 使用率の記録、benchmark の入力）。
# {
#   "責務": {"MoveStats": "手の出所ごとの件数と fallback の割合を集計する"},
#   "フィールド": {
#     "moves": "選んだ手の総数",
#     "by_source": "出所ごとの件数",
#     "fallback_moves": "fallback の手の件数",
#     "comparisons": "MEDIUM の比較を行った件数"
#   },
#   "補足": ["fallback_rate は fallback の件数 / 総数（小数 6 桁、総数 0 なら 0）"]
# }
@dataclass
class MoveStats:
    moves: int = 0
    fallback_moves: int = 0
    comparisons: int = 0
    by_source: dict[str, int] = field(default_factory=dict)

    # {
    #   "責務": {"record": "1 手の選択結果を集計に加える"},
    #   "引数": {"choice": "選んだ手と根拠"},
    #   "副作用": {"self": "件数を更新する"}
    # }
    def record(self, choice: MoveChoice) -> None:
        self.moves += 1
        self.by_source[choice.source] = self.by_source.get(choice.source, 0) + 1
        if choice.fallback_used:
            self.fallback_moves += 1
        if choice.comparison is not None:
            self.comparisons += 1

    # {
    #   "責務": {"fallback_rate": "fallback を使った手の割合を返す"},
    #   "戻り値": {"rate": "0 以上 1 以下（小数 6 桁。総数が 0 なら 0.0）"}
    # }
    def fallback_rate(self) -> float:
        if self.moves == 0:
            return 0.0
        return round(self.fallback_moves / self.moves, 6)


# 番犬ヌーヌーの着手選択の本体。1 局ごとに縄張りの追跡を作り直す。
# {
#   "責務": {"BankenNunuEngine": "縄張り・専門モデル・fallback・定跡を束ねて、局ごとに着手を選ぶ"},
#   "フィールド": {
#     "tracker": "対局中の縄張り追跡",
#     "specialist": "専門モデル",
#     "fallback": "fallback（無ければ None）",
#     "opening": "定跡（ROUTE 用、無ければ None）",
#     "medium_prefers": "MEDIUM の比較で選ぶ側",
#     "stats": "手の出所の集計"
#   },
#   "補足": ["数値（しきい値など）は FamiliarityPolicy で与え、リーグ結果から caller が更新する"]
# }
class BankenNunuEngine:
    # {
    #   "責務": {"__init__": "縄張りと部品を受け取り、最初の局の追跡を作る"},
    #   "引数": {
    #     "territory": "縄張りの定義",
    #     "policy": "信頼度のしきい値",
    #     "specialist": "専門モデル",
    #     "fallback": "fallback（無ければ None）",
    #     "opening": "定跡（ROUTE 用、無ければ None）",
    #     "medium_prefers": "MEDIUM の比較で選ぶ側（specialist か fallback）"
    #   },
    #   "エラー": {"ValueError": "medium_prefers が不正な時"}
    # }
    def __init__(
        self,
        territory: OpeningTerritory,
        policy: FamiliarityPolicy,
        specialist: MoveSource,
        fallback: MoveSource | None = None,
        opening: MoveSource | None = None,
        medium_prefers: str = DEFAULT_MEDIUM_PREFERS,
    ) -> None:
        if medium_prefers not in MEDIUM_PREFERS:
            raise ValueError("medium_prefers は specialist か fallback が必要です")
        self.territory = territory
        self.policy = policy
        self.specialist = specialist
        self.fallback = fallback
        self.opening = opening
        self.medium_prefers = medium_prefers
        self.tracker = TerritoryTracker(territory, policy)
        self.stats = MoveStats()

    # {
    #   "責務": {"new_game": "次の局のために縄張りの追跡を作り直す（集計は残す）"},
    #   "副作用": {"self": "tracker を新しくする"}
    # }
    def new_game(self) -> None:
        self.tracker = TerritoryTracker(self.territory, self.policy)

    # {
    #   "責務": {"choose": "1 手後の観測から着手を選び、集計に加える"},
    #   "処理": ["choose_move で選ぶ", "stats に記録する"],
    #   "引数": {"obs": "1 手後の観測", "legal_moves": "合法手の列"},
    #   "戻り値": {"choice": "選んだ手と根拠"},
    #   "副作用": {"self": "tracker の履歴と stats を更新する"},
    #   "エラー": {"ValueError": "合法手が空の時", "EngineError": "合法手が得られない時", "RuntimeError": "逸脱後に ROUTE へ戻った時"}
    # }
    def choose(self, obs: Observation, legal_moves: Sequence[str]) -> MoveChoice:
        choice = choose_move(
            self.tracker,
            obs,
            legal_moves,
            self.specialist,
            self.fallback,
            self.opening,
            self.medium_prefers,
        )
        self.stats.record(choice)
        return choice


# 生成ジョブから runner に渡す開始局面の手列を作る（分割 3 の route からの接続）。
# {
#   "責務": {"start_moves_for_job": "anchor 起点のジョブは anchor への経路を、通しのジョブは None（既定の開始）を返す"},
#   "処理": [
#     "kind が anchor なら anchor_routes から anchor_id の経路を取る（無い・空なら拒否）",
#     "kind が full なら None を返し、runner の既定の開始（ランダムな開始局面）に任せる",
#     "それ以外の kind は拒否する"
#   ],
#   "引数": {
#     "job": "生成ジョブ（build_generation_plan の要素）",
#     "anchor_routes": "anchor_id から anchor への手の列（caller が作る。合法性は caller が保証する）"
#   },
#   "戻り値": {"moves": "runner の開始局面の手列（通しの件は None）"},
#   "エラー": {"ValueError": "anchor の経路が無い・空、または kind が不正な時"},
#   "補足": ["経路が anchor に実際に到達するかは検査しない（caller が保証する、#202）"]
# }
def start_moves_for_job(job: GenerationJob, anchor_routes: Mapping[str, Sequence[str]]) -> list[str] | None:
    if job.kind == "anchor":
        if job.anchor_id is None or job.anchor_id not in anchor_routes:
            raise ValueError("anchor の経路がありません")
        route = list(anchor_routes[job.anchor_id])
        if not route:
            raise ValueError("anchor の経路が空です")
        return route
    if job.kind == "full":
        return None
    raise ValueError("生成ジョブの kind が不正です")
