#!/usr/bin/env python3
"""番犬ヌーヌーの Opening Territory 部品（ゲーム非依存、標準ライブラリのみ）。

局面と着手は不透明な文字列として扱い、将棋の定跡名や合法手生成には依存しません。
将棋の adapter は後続 Issue（#202 の分割 2）で作ります。
分割 1（#508）の範囲は縄張り・状態遷移・追跡だけです。
"""

from __future__ import annotations

from dataclasses import dataclass
from enum import Enum
from typing import Callable, Sequence

# 縄張りの状態。単純な bool の in_book にしないため、4 状態に分ける。
# {
#   "責務": {"TerritoryState": "対局中の局面が定跡・専門領域のどこにあるかを表す状態"},
#   "補足": ["状態は目標局面への誘導に使わず、専門知識が効く領域かどうかの分類にだけ使う"]
# }
class TerritoryState(str, Enum):
    ROUTE = "ROUTE"
    IN_TERRITORY = "IN_TERRITORY"
    NEAR_TERRITORY = "NEAR_TERRITORY"
    OUT_OF_TERRITORY = "OUT_OF_TERRITORY"


# 局面の一致の種類。exact route / exact position / transposition / near を区別する。
# {
#   "責務": {"MatchKind": "縄張りの経路・anchor との一致の種類を表す"},
#   "補足": ["EXACT_ROUTE は経路が canonical route の接頭辞であることを表す"]
# }
class MatchKind(str, Enum):
    EXACT_ROUTE = "EXACT_ROUTE"
    EXACT_POSITION = "EXACT_POSITION"
    TRANSPOSITION = "TRANSPOSITION"
    NEAR = "NEAR"
    NONE = "NONE"


# 専門性の信頼度の段階。familiarity の score を 3 段階に分ける。
# {
#   "責務": {"FamiliarityLevel": "familiarity の score を high / medium / low に分けた段階を表す"},
#   "補足": ["閾値は FamiliarityPolicy で与える"]
# }
class FamiliarityLevel(str, Enum):
    HIGH = "HIGH"
    MEDIUM = "MEDIUM"
    LOW = "LOW"


# 縄張りの定義。canonical route と anchor を持つ、ゲーム非依存の値。
# {
#   "責務": {"OpeningTerritory": "特定の定跡・局面領域の定義を保持し、入力を検査する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子",
#     "game_id": "ゲームの識別子（例: shogi）",
#     "ruleset": "ルールの識別子",
#     "canonical_routes": "正規の定跡経路の一覧。各経路は着手の tuple",
#     "anchor_positions": "専門学習の起点となる局面識別子の一覧",
#     "allowed_variations": "正規として扱う変化の経路の一覧",
#     "max_opening_ply": "定跡として扱う最大手数"
#   },
#   "エラー": {"ValueError": "識別子が空、経路や anchor が空、手数が負の時"},
#   "補足": ["手数だけでは縄張りを判定しない。経路・局面の一致で判定する"]
# }
@dataclass(frozen=True)
class OpeningTerritory:
    territory_id: str
    game_id: str
    ruleset: str
    canonical_routes: tuple[tuple[str, ...], ...]
    anchor_positions: tuple[str, ...]
    allowed_variations: tuple[tuple[str, ...], ...]
    max_opening_ply: int

    # {
    #   "責務": {"__post_init__": "縄張りの入力が空でないことと手数が負でないことを検査する"},
    #   "処理": ["識別子を検査する", "経路と anchor が空でないか検査する", "手数が 0 以上か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        # 識別子は空でないこと
        for name, value in (("territory_id", self.territory_id), ("game_id", self.game_id), ("ruleset", self.ruleset)):
            if not value:
                raise ValueError(f"{name} が空です")
        # 正規経路は 1 本以上、各経路は空でないこと
        if not self.canonical_routes or any(len(route) == 0 for route in self.canonical_routes):
            raise ValueError("canonical_routes は 1 本以上の空でない経路が必要です")
        # anchor は 1 つ以上必要
        if not self.anchor_positions:
            raise ValueError("anchor_positions は 1 つ以上必要です")
        # 変化の経路に空の経路は含めない
        if any(len(route) == 0 for route in self.allowed_variations):
            raise ValueError("allowed_variations に空の経路は含められません")
        # 手数は 0 以上
        if self.max_opening_ply < 0:
            raise ValueError("max_opening_ply は 0 以上が必要です")


# 縄張りの判定しきい値（#202）。値は実測後に定義する。
# {
#   "責務": {"FamiliarityPolicy": "familiarity の score と段階の判定しきい値を保持する"},
#   "フィールド": {
#     "high_threshold": "この値以上なら HIGH",
#     "low_threshold": "この値未満なら LOW",
#     "max_distance": "anchor からこの手数以上離れると距離の分を 0 にする",
#     "min_coverage": "学習データの visit がこの回数以上で coverage の分を 1 にする"
#   },
#   "エラー": {"ValueError": "しきい値が 0 から 1 の範囲外、または low が high を超える時"},
#   "補足": ["既定値の仮の値は #202 の実測後に定義する"]
# }
@dataclass(frozen=True)
class FamiliarityPolicy:
    high_threshold: float = 0.8  # 仮の値: #202（実測後に定義）
    low_threshold: float = 0.4  # 仮の値: #202（実測後に定義）
    max_distance: int = 4  # 仮の値: #202（実測後に定義）
    min_coverage: int = 10  # 仮の値: #202（実測後に定義）

    # {
    #   "責務": {"__post_init__": "しきい値の範囲と大小関係を検査する"},
    #   "処理": ["しきい値が 0 から 1 か検査する", "low が high 以下か検査する", "距離と visit の基準が 1 以上か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        # しきい値は 0 から 1 の範囲
        if not (0.0 <= self.low_threshold <= 1.0 and 0.0 <= self.high_threshold <= 1.0):
            raise ValueError("しきい値は 0 から 1 の範囲が必要です")
        if self.low_threshold > self.high_threshold:
            raise ValueError("low_threshold は high_threshold 以下が必要です")
        # 基準は 1 以上
        if self.max_distance < 1 or self.min_coverage < 1:
            raise ValueError("max_distance と min_coverage は 1 以上が必要です")


# 局面 1 つ分の観測。caller が盤面から作る。
# {
#   "責務": {"Observation": "対局中の 1 手後の局面を、縄張りの判定に必要な値だけで表す"},
#   "フィールド": {
#     "position_id": "現在の局面の識別子",
#     "route": "開始局面からの着手の列",
#     "equivalent_anchor_ids": "同型へ合流した anchor の識別子の集合（transposition 用）",
#     "anchor_distance": "最も近い anchor からの手数の距離",
#     "coverage_visits": "学習データで同じ局面が visit された回数"
#   },
#   "補足": ["同型の判定は caller が行う。make_observation は判定関数を受け取って結果を作る（将棋の SFEN 判定は分割 2 の範囲のため、本 v1 では未接続: #508）", "familiarity の入力に特徴量距離・分岐の深さは加えない。値を作る側が未実装のため（依存先は設計書の #508 の節: #508）"]
# }
@dataclass(frozen=True)
class Observation:
    position_id: str
    route: tuple[str, ...]
    anchor_distance: int
    coverage_visits: int
    equivalent_anchor_ids: frozenset[str] = frozenset()


# 2 つの局面識別子が同型かを返す判定関数の型。引数は (局面の識別子, anchor の識別子)。
# {
#   "責務": {"EquivalenceJudge": "局面識別子の組が同型かを返す判定関数の型を表す"},
#   "補足": ["判定の中身（SFEN の同型判定など）は caller が持つ。同型と確かめられない時は False を返す（#508）"]
# }
EquivalenceJudge = Callable[[str, str], bool]


# 同型判定の結果を使って、局面 1 つ分の観測を作る。
# {
#   "責務": {"make_observation": "判定関数で anchor との同型を求め、TRANSPOSITION 用の集合つきの Observation を作る"},
#   "処理": ["局面と同じ識別子の anchor は集合から除く（完全一致は EXACT_POSITION で扱う）", "判定関数が True を返す anchor を同型の集合に入れる", "Observation を作る"],
#   "引数": {
#     "territory": "縄張りの定義（anchor の一覧を使う）",
#     "judge": "同型判定の関数 (局面, anchor) -> bool",
#     "position_id": "現在の局面の識別子",
#     "route": "開始局面からの着手の列",
#     "anchor_distance": "最も近い anchor からの手数の距離",
#     "coverage_visits": "学習データで同じ局面が visit された回数"
#   },
#   "戻り値": {"observation": "判定に使う観測"},
#   "エラー": "なし。負の距離や visit の検査は familiarity_score が ValueError で行う",
#   "補足": ["判定関数が未接続の部分を True とみなさない。判定に使う値は judge の戻り値だけ（#508）"]
# }
def make_observation(
    territory: OpeningTerritory,
    judge: EquivalenceJudge,
    position_id: str,
    route: Sequence[str],
    anchor_distance: int,
    coverage_visits: int,
) -> Observation:
    # 局面と同じ識別子の anchor は完全一致として別に扱うため、同型の集合には入れない
    equivalent = frozenset(
        anchor for anchor in territory.anchor_positions if anchor != position_id and judge(position_id, anchor)
    )
    return Observation(position_id, tuple(route), anchor_distance, coverage_visits, equivalent)


# 判定の結果。状態と、判定の根拠になった値を持つ。
# {
#   "責務": {"TerritoryDecision": "1 手後の縄張り判定の結果を保持する"},
#   "フィールド": {
#     "state": "縄張りの状態",
#     "match_kind": "一致の種類",
#     "familiarity_level": "信頼度の段階",
#     "fallback_comparison": "専門モデルと fallback の候補を比べるか",
#     "reason": "判定の理由（日本語の短い説明）",
#     "on_route": "正規経路の上での判定なら True、定跡から逸脱した後の判定なら False"
#   },
#   "補足": ["on_route は既定値を持たず、作るすべての箇所で明示する"]
# }
@dataclass(frozen=True)
class TerritoryDecision:
    state: TerritoryState
    match_kind: MatchKind
    familiarity_level: FamiliarityLevel
    fallback_comparison: bool
    reason: str
    on_route: bool


# 局面の信頼度 score を決定的に計算する。
# {
#   "責務": {"familiarity_score": "anchor からの距離と学習データの visit から 0 から 1 の score を求める"},
#   "処理": ["距離の基準から距離の分を求める", "visit の基準から coverage の分を求める", "両者の積を小数 6 桁で丸める"],
#   "引数": {
#     "distance": "anchor からの手数の距離（0 以上）",
#     "coverage_visits": "学習データの visit 回数（0 以上）",
#     "policy": "判定しきい値"
#   },
#   "戻り値": {"score": "0 以上 1 以下の信頼度"},
#   "エラー": {"ValueError": "距離または visit が負の時"},
#   "補足": ["同じ入力には同じ値を返す。learned OOD detector は使わない"]
# }
def familiarity_score(distance: int, coverage_visits: int, policy: FamiliarityPolicy) -> float:
    # 入力は負であってはならない
    if distance < 0 or coverage_visits < 0:
        raise ValueError("distance と coverage_visits は 0 以上が必要です")
    # 距離が遠いほど 0 に近づく
    distance_part = max(0.0, 1.0 - distance / policy.max_distance)
    # visit が少ないほど 0 に近づく
    coverage_part = min(1.0, coverage_visits / policy.min_coverage)
    return round(distance_part * coverage_part, 6)


# score を段階に分ける。
# {
#   "責務": {"level_of": "信頼度 score を HIGH / MEDIUM / LOW の段階に分ける"},
#   "引数": {"score": "0 以上 1 以下の信頼度", "policy": "判定しきい値"},
#   "戻り値": {"level": "信頼度の段階"}
# }
def level_of(score: float, policy: FamiliarityPolicy) -> FamiliarityLevel:
    # high 以上は HIGH
    if score >= policy.high_threshold:
        return FamiliarityLevel.HIGH
    # low 以上 high 未満は MEDIUM
    if score >= policy.low_threshold:
        return FamiliarityLevel.MEDIUM
    return FamiliarityLevel.LOW


# 経路が縄張りの正規経路（または許される変化）の接頭辞かを判定する。
# {
#   "責務": {"is_route_prefix": "経路が canonical route か allowed variation の接頭辞かを判定する"},
#   "引数": {"territory": "縄張りの定義", "route": "開始局面からの着手の列"},
#   "戻り値": {"matched": "接頭辞なら True"},
#   "補足": ["経路の長さが max_opening_ply を超える判定は呼び出し側で行う"]
# }
def is_route_prefix(territory: OpeningTerritory, route: Sequence[str]) -> bool:
    # 空の経路（開始局面）は常に接頭辞
    target = tuple(route)
    for full in territory.canonical_routes + territory.allowed_variations:
        if len(target) <= len(full) and full[: len(target)] == target:
            return True
    return False


# 1 手後の観測から縄張りの状態を決める（記憶を持たない判定）。
# {
#   "責務": {"classify": "観測から ROUTE / IN / NEAR / OUT のいずれかを決める"},
#   "処理": ["経路が正規の接頭辞で、手数が上限以内かを見る", "anchor への一致の種類を求める", "familiarity を求めて段階を決める", "正規経路上なら ROUTE か IN を、逸脱後なら段階と一致から状態を選ぶ"],
#   "引数": {
#     "territory": "縄張りの定義",
#     "obs": "1 手後の観測",
#     "policy": "信頼度のしきい値"
#   },
#   "戻り値": {"decision": "状態・一致の種類・信頼度の段階・比較の要否・理由・正規経路上かどうか"},
#   "補足": [
#     "定跡から外れた後は、盤面の類似だけで定跡へ戻す判定をしない",
#     "anchor に到達していても、信頼度が低ければ OUT にする",
#     "正規経路上の判定（on_route=True）と逸脱後の判定（on_route=False）を区別し、逸脱の判定は tracker が使う"
#   ]
# }
def classify(territory: OpeningTerritory, obs: Observation, policy: FamiliarityPolicy) -> TerritoryDecision:
    # 経路が正規で、手数が上限以内か
    on_route = is_route_prefix(territory, obs.route) and len(obs.route) <= territory.max_opening_ply
    # anchor への一致の種類
    if obs.position_id in territory.anchor_positions:
        anchor_kind = MatchKind.EXACT_POSITION
    elif obs.equivalent_anchor_ids & set(territory.anchor_positions):
        anchor_kind = MatchKind.TRANSPOSITION
    else:
        anchor_kind = MatchKind.NONE
    # 信頼度の段階
    score = familiarity_score(obs.anchor_distance, obs.coverage_visits, policy)
    level = level_of(score, policy)

    # 正規経路の上で anchor に届いていない
    if on_route and anchor_kind is MatchKind.NONE:
        return TerritoryDecision(TerritoryState.ROUTE, MatchKind.EXACT_ROUTE, level, False, "canonical route 上で anchor に未到達", True)
    # 正規経路の上で anchor に届いた
    if on_route:
        return TerritoryDecision(TerritoryState.IN_TERRITORY, anchor_kind, level, False, "canonical route 上で anchor に到達", True)
    # 定跡から外れた後の判定（段階で決める）
    if level is FamiliarityLevel.HIGH:
        # anchor に合流していれば IN、そうでなければ NEAR として専門モデルを続ける
        if anchor_kind is not MatchKind.NONE:
            return TerritoryDecision(TerritoryState.IN_TERRITORY, anchor_kind, level, False, "逸脱後も anchor に合流し信頼度が高い", False)
        return TerritoryDecision(TerritoryState.NEAR_TERRITORY, MatchKind.NEAR, level, False, "逸脱後も信頼度が高い", False)
    if level is FamiliarityLevel.MEDIUM:
        # 専門モデルと fallback の候補を比べる
        return TerritoryDecision(TerritoryState.NEAR_TERRITORY, MatchKind.NEAR, level, True, "逸脱後で信頼度が中程度のため候補を比較", False)
    return TerritoryDecision(TerritoryState.OUT_OF_TERRITORY, MatchKind.NONE, level, False, "信頼度が低く縄張りの外", False)


# 対局中の縄張り状態を履歴付きで追う。ROUTE に一度戻ることを禁止する。
# {
#   "責務": {"TerritoryTracker": "対局中の観測を順に判定し、状態の履歴を保持する"},
#   "フィールド": {
#     "territory": "縄張りの定義",
#     "policy": "信頼度のしきい値",
#     "history": "判定結果の時系列"
#   },
#   "エラー": {"RuntimeError": "逸脱後に ROUTE へ戻る判定が出た時（内部の不変条件違反）"},
#   "補足": ["定跡へ無理やり戻る原則禁止を、状態の列で守る"]
# }
class TerritoryTracker:
    # {
    #   "責務": {"__init__": "縄張りと信頼度のしきい値を受け取り、履歴を空で始める"},
    #   "引数": {"territory": "縄張りの定義", "policy": "信頼度のしきい値"}
    # }
    def __init__(self, territory: OpeningTerritory, policy: FamiliarityPolicy | None = None) -> None:
        self.territory = territory
        self.policy = policy or FamiliarityPolicy()
        self.history: list[TerritoryDecision] = []

    # {
    #   "責務": {"observe": "1 手後の観測を判定し、履歴に追加する"},
    #   "処理": ["classify で判定する", "過去に正規経路から逸脱した判定があるかを確かめる", "逸脱後に ROUTE が出ていないか確かめる", "履歴に追加する"],
    #   "引数": {"obs": "1 手後の観測"},
    #   "戻り値": {"decision": "今回の判定結果"},
    #   "エラー": {"RuntimeError": "逸脱後に ROUTE が出た時"},
    #   "補足": ["正規経路上で anchor に到達した後の ROUTE は逸脱ではないため拒否しない"]
    # }
    def observe(self, obs: Observation) -> TerritoryDecision:
        decision = classify(self.territory, obs, self.policy)
        # 過去に正規経路から外れた判定があった後で ROUTE に戻るのは禁止
        deviated = any(not item.on_route for item in self.history)
        if deviated and decision.state is TerritoryState.ROUTE:
            raise RuntimeError("逸脱の後に ROUTE へ戻る判定は禁止です")
        self.history.append(decision)
        return decision

