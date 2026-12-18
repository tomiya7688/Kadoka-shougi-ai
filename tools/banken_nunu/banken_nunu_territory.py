#!/usr/bin/env python3
"""番犬ヌーヌーの Opening Territory 部品（ゲーム非依存、標準ライブラリのみ）。

局面と着手は不透明な文字列として扱い、将棋の定跡名や合法手生成には依存しません。
将棋の adapter は後続 Issue（#202 の分割 2）で作ります。
"""

from __future__ import annotations

import hashlib
import json
from dataclasses import dataclass
from enum import Enum
from typing import Mapping, Protocol, Sequence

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


# 逸脱の分類。定跡から外れた相手の手を canonical / counter / weird に分ける。
# {
#   "責務": {"DeviationBucket": "相手の定跡逸脱を、学習データの bucket として分類する"},
#   "補足": ["分類の定義は暫定で、#202 の実測後に見直す"]
# }
class DeviationBucket(str, Enum):
    CANONICAL = "canonical"
    COUNTER = "counter"
    WEIRD = "weird"


# データの出所。外部データは専門 Dataset へ無条件には混ぜない。
# {
#   "責務": {"DataSource": "学習データの出所（自己対局・リーグ・外部）を表す"},
#   "補足": ["external は承認があった時だけ専門 Dataset に入れる"]
# }
class DataSource(str, Enum):
    SELF = "self"
    LEAGUE = "league"
    EXTERNAL = "external"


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


# 縄張りの判定しきい値。仮の値は Issue 番号を同じ行に書く（実測後に定義します）。
# {
#   "責務": {"FamiliarityPolicy": "familiarity の score と段階の判定しきい値を保持する"},
#   "フィールド": {
#     "high_threshold": "この値以上なら HIGH",
#     "low_threshold": "この値未満なら LOW",
#     "max_distance": "anchor からこの手数以上離れると距離の分を 0 にする",
#     "min_coverage": "学習データの visit がこの回数以上で coverage の分を 1 にする"
#   },
#   "エラー": {"ValueError": "しきい値が 0 から 1 の範囲外、または low が high を超える時"},
#   "補足": ["既定値はすべて仮の値で、実測後に定義する"]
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
#   "補足": ["同型の判定は caller が行い、ここでは結果だけを受け取る"]
# }
@dataclass(frozen=True)
class Observation:
    position_id: str
    route: tuple[str, ...]
    anchor_distance: int
    coverage_visits: int
    equivalent_anchor_ids: frozenset[str] = frozenset()


# 判定の結果。状態と、判定の根拠になった値を持つ。
# {
#   "責務": {"TerritoryDecision": "1 手後の縄張り判定の結果を保持する"},
#   "フィールド": {
#     "state": "縄張りの状態",
#     "match_kind": "一致の種類",
#     "familiarity_level": "信頼度の段階",
#     "fallback_comparison": "専門モデルと fallback の候補を比べるか",
#     "reason": "判定の理由（日本語の短い説明）"
#   }
# }
@dataclass(frozen=True)
class TerritoryDecision:
    state: TerritoryState
    match_kind: MatchKind
    familiarity_level: FamiliarityLevel
    fallback_comparison: bool
    reason: str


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
#   "処理": ["経路が正規の接頭辞で、手数が上限以内かを見る", "anchor への一致の種類を求める", "familiarity を求めて段階を決める", "段階と一致から状態を選ぶ"],
#   "引数": {
#     "territory": "縄張りの定義",
#     "obs": "1 手後の観測",
#     "policy": "信頼度のしきい値"
#   },
#   "戻り値": {"decision": "状態・一致の種類・信頼度の段階・比較の要否・理由"},
#   "補足": [
#     "定跡から外れた後は、盤面の類似だけで定跡へ戻す判定をしない",
#     "anchor に到達していても、信頼度が低ければ OUT にする"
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
        return TerritoryDecision(TerritoryState.ROUTE, MatchKind.EXACT_ROUTE, level, False, "canonical route 上で anchor に未到達")
    # 正規経路の上で anchor に届いた
    if on_route:
        return TerritoryDecision(TerritoryState.IN_TERRITORY, anchor_kind, level, False, "canonical route 上で anchor に到達")
    # 定跡から外れた後の判定（段階で決める）
    if level is FamiliarityLevel.HIGH:
        # anchor に合流していれば IN、そうでなければ NEAR として専門モデルを続ける
        if anchor_kind is not MatchKind.NONE:
            return TerritoryDecision(TerritoryState.IN_TERRITORY, anchor_kind, level, False, "逸脱後も anchor に合流し信頼度が高い")
        return TerritoryDecision(TerritoryState.NEAR_TERRITORY, MatchKind.NEAR, level, False, "逸脱後も信頼度が高い")
    if level is FamiliarityLevel.MEDIUM:
        # 専門モデルと fallback の候補を比べる
        return TerritoryDecision(TerritoryState.NEAR_TERRITORY, MatchKind.NEAR, level, True, "逸脱後で信頼度が中程度のため候補を比較")
    return TerritoryDecision(TerritoryState.OUT_OF_TERRITORY, MatchKind.NONE, level, False, "信頼度が低く縄張りの外")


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
    #   "処理": ["classify で判定する", "ROUTE へ戻っていないか確かめる", "履歴に追加する"],
    #   "引数": {"obs": "1 手後の観測"},
    #   "戻り値": {"decision": "今回の判定結果"},
    #   "エラー": {"RuntimeError": "逸脱後に ROUTE が出た時"}
    # }
    def observe(self, obs: Observation) -> TerritoryDecision:
        decision = classify(self.territory, obs, self.policy)
        # 過去に ROUTE 以外へ出ていた後で ROUTE に戻るのは禁止
        left_route = any(item.state is not TerritoryState.ROUTE for item in self.history)
        if left_route and decision.state is TerritoryState.ROUTE:
            raise RuntimeError("逸脱の後に ROUTE へ戻る判定は禁止です")
        self.history.append(decision)
        return decision


# 着手の出所。専門モデル・fallback・定跡ポリシーはこの I/F で交換する。
# {
#   "責務": {"MoveSource": "局面と合法手から着手を 1 つ選ぶ部品の共通 I/F"},
#   "補足": ["None を返した時は、呼び出し側が次の候補へ回す"]
# }
class MoveSource(Protocol):
    # {
    #   "責務": {"select_move": "局面と合法手から着手を 1 つ選ぶ"},
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "選んだ着手。選べない時は None"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None:
        ...


# 着手の選択結果。どの部品が選んだかと、fallback を使ったかを記録する。
# {
#   "責務": {"ChoiceResult": "着手・出所・fallback 使用の有無・候補の両方を保持する"},
#   "フィールド": {
#     "move": "最終的に選んだ着手",
#     "source": "着手を選んだ部品の名前（specialist / fallback / opening）",
#     "fallback_used": "fallback の候補を最終着手にしたか",
#     "specialist_proposal": "専門モデルの候補（無ければ None）",
#     "fallback_proposal": "fallback の候補（比較しなかった時は None）"
#   }
# }
@dataclass(frozen=True)
class ChoiceResult:
    move: str
    source: str
    fallback_used: bool
    specialist_proposal: str | None
    fallback_proposal: str | None


# 状態に応じて、専門モデル・fallback・定跡ポリシーの候補から着手を選ぶ。
# {
#   "責務": {"choose_move": "縄張りの状態に応じて着手の出所を決め、着手を 1 つ選ぶ"},
#   "処理": [
#     "合法手が空なら失敗にする",
#     "ROUTE なら定跡ポリシーを使い、無ければ専門モデルへ回す",
#     "IN と NEAR は専門モデルを使い、無効なら fallback へ回す",
#     "OUT は fallback を使う（無ければ失敗）",
#     "比較が必要な時は両方の候補を記録し、専門モデルの候補を選ぶ"
#   ],
#   "引数": {
#     "decision": "縄張り判定の結果",
#     "position_id": "局面の識別子",
#     "route": "開始局面からの着手の列",
#     "legal_moves": "合法手の列",
#     "specialist": "専門モデル（None 可）",
#     "fallback": "fallback の着手源（None 可）",
#     "opening": "定跡ポリシー（None 可）"
#   },
#   "戻り値": {"result": "着手と出所、fallback 使用の記録"},
#   "エラー": {"ValueError": "合法手が空、または選べる候補が無い時"},
#   "補足": ["専門モデルの着手が合法手に無い時は無効として扱う"]
# }
def choose_move(
    decision: TerritoryDecision,
    position_id: str,
    route: Sequence[str],
    legal_moves: Sequence[str],
    specialist: MoveSource | None,
    fallback: MoveSource | None,
    opening: MoveSource | None,
) -> ChoiceResult:
    # 合法手が無ければ選べない
    if not legal_moves:
        raise ValueError("合法手が空のため着手を選べません")
    legal = set(legal_moves)

    # 無効な候補（None・合法手外）を除く
    def valid(move: str | None) -> str | None:
        return move if move is not None and move in legal else None

    # 専門モデルの候補
    spec_move = valid(specialist.select_move(position_id, legal_moves)) if specialist else None
    # fallback の候補（比較が必要な時と、OUT・無効時だけ使う）
    fb_move: str | None = None

    # 定跡ポリシーを使う状態
    if decision.state is TerritoryState.ROUTE:
        opening_move = valid(opening.select_move(position_id, legal_moves)) if opening else None
        if opening_move is not None:
            return ChoiceResult(opening_move, "opening", False, spec_move, None)
        # 定跡の候補が無い時は専門モデルへ回す
        if spec_move is not None:
            return ChoiceResult(spec_move, "specialist", False, spec_move, None)
        raise ValueError("ROUTE で選べる候補がありません")

    # 信頼度が低い領域は fallback を使う
    if decision.state is TerritoryState.OUT_OF_TERRITORY:
        fb_move = valid(fallback.select_move(position_id, legal_moves)) if fallback else None
        if fb_move is None:
            raise ValueError("OUT_OF_TERRITORY で fallback が無い、または選べません")
        return ChoiceResult(fb_move, "fallback", True, spec_move, fb_move)

    # IN と NEAR は専門モデルを使う
    if decision.fallback_comparison and fallback is not None:
        fb_move = valid(fallback.select_move(position_id, legal_moves))
    if spec_move is not None:
        # 比較の結果は記録し、既定では専門モデルの候補を選ぶ
        return ChoiceResult(spec_move, "specialist", False, spec_move, fb_move)
    # 専門モデルが無効なら fallback へ回す
    if fb_move is None and fallback is not None:
        fb_move = valid(fallback.select_move(position_id, legal_moves))
    if fb_move is None:
        raise ValueError("専門モデルと fallback のどちらも有効な着手を返しませんでした")
    return ChoiceResult(fb_move, "fallback", True, spec_move, fb_move)


# 学習データの出所情報。専門 Dataset の provenance として必要なタグを持つ。
# {
#   "責務": {"Provenance": "学習データの出所（縄張り・anchor・経路・逸脱・設定）を保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子",
#     "anchor_id": "anchor の識別子",
#     "route_id": "経路の識別子",
#     "generation": "世代の番号",
#     "opponent": "対戦相手の識別子",
#     "source": "データの出所（self / league / external）",
#     "deviation_ply": "相手が定跡から外れた手数（外れていなければ -1）",
#     "territory_state_at_start": "生成開始時の縄張り状態",
#     "familiarity": "生成開始時の信頼度 score",
#     "seed": "生成に使った seed",
#     "config_hash": "生成設定の sha256（16 進 64 桁）"
#   }
# }
@dataclass(frozen=True)
class Provenance:
    territory_id: str
    anchor_id: str
    route_id: str
    generation: int
    opponent: str
    source: DataSource
    deviation_ply: int
    territory_state_at_start: TerritoryState
    familiarity: float
    seed: int
    config_hash: str


# provenance の必須キー。欠けたものは拒否する。
PROVENANCE_KEYS: tuple[str, ...] = (
    "territory_id",
    "anchor_id",
    "route_id",
    "generation",
    "opponent",
    "source",
    "deviation_ply",
    "territory_state_at_start",
    "familiarity",
    "seed",
    "config_hash",
)


# 辞書から provenance を作り、型と範囲を検査する。
# {
#   "責務": {"parse_provenance": "辞書の provenance を検査して Provenance にする"},
#   "処理": ["必須キーが揃うか見る", "source と state を列挙値へ変換する", "config_hash の形式と数値の範囲を見る"],
#   "引数": {"data": "provenance の辞書"},
#   "戻り値": {"provenance": "検査済みの Provenance"},
#   "エラー": {"ValueError": "キーの不足、列挙値の誤り、形式の誤りがある時"}
# }
def parse_provenance(data: Mapping[str, object]) -> Provenance:
    # 必須キーの不足を先に検出する
    missing = [key for key in PROVENANCE_KEYS if key not in data]
    if missing:
        raise ValueError("provenance の必須キーが不足: " + ", ".join(missing))
    try:
        source = DataSource(data["source"])
        state = TerritoryState(data["territory_state_at_start"])
    except ValueError as exc:
        raise ValueError("source または territory_state_at_start が不正です") from exc
    config_hash = str(data["config_hash"])
    # sha256 の 16 進 64 桁
    if len(config_hash) != 64 or any(ch not in "0123456789abcdef" for ch in config_hash):
        raise ValueError("config_hash は小文字の 16 進 64 桁が必要です")
    # 世代と逸脱手数は整数
    generation = int(data["generation"])  # type: ignore[call-overload]
    deviation_ply = int(data["deviation_ply"])  # type: ignore[call-overload]
    if generation < 0 or deviation_ply < -1:
        raise ValueError("generation は 0 以上、deviation_ply は -1 以上が必要です")
    return Provenance(
        territory_id=str(data["territory_id"]),
        anchor_id=str(data["anchor_id"]),
        route_id=str(data["route_id"]),
        generation=generation,
        opponent=str(data["opponent"]),
        source=source,
        deviation_ply=deviation_ply,
        territory_state_at_start=state,
        familiarity=float(data["familiarity"]),  # type: ignore[arg-type]
        seed=int(data["seed"]),  # type: ignore[call-overload]
        config_hash=config_hash,
    )


# 専門 Dataset に入れてよいかを判定する。外部データは承認が無ければ入れない。
# {
#   "責務": {"is_admissible_for_specialist": "provenance の出所から専門 Dataset への採用可否を決める"},
#   "引数": {"prov": "検査済みの provenance", "external_approved": "外部データの採用が承認されたか"},
#   "戻り値": {"admissible": "採用してよければ True"},
#   "補足": ["他 AI のデータを無条件に専門 Dataset へ混ぜない（#202 の方針）"]
# }
def is_admissible_for_specialist(prov: Provenance, external_approved: bool = False) -> bool:
    # 自己対局・リーグのデータは採用してよい
    if prov.source in (DataSource.SELF, DataSource.LEAGUE):
        return True
    # 外部データは承認があった時だけ採用する
    return external_approved


# 相手の逸脱を canonical / counter / weird に分類する。
# {
#   "責務": {"classify_deviation": "逸脱した手を、学習データの bucket に分類する"},
#   "処理": ["許される変化なら canonical にする", "咎められたなら counter にする", "それ以外は weird にする"],
#   "引数": {
#     "in_allowed_variation": "許される変化の中にあるか",
#     "punished": "専門モデル側が有利に咎めたか（探索や評価で caller が決める）"
#   },
#   "戻り値": {"bucket": "逸脱の bucket"},
#   "補足": ["分類の定義は暫定（#202）。実測後に見直す"]
# }
def classify_deviation(in_allowed_variation: bool, punished: bool) -> DeviationBucket:
    # 許される変化は canonical
    if in_allowed_variation:
        return DeviationBucket.CANONICAL
    # 咎められた逸脱は counter
    if punished:
        return DeviationBucket.COUNTER
    return DeviationBucket.WEIRD


# 生成データの配分を、anchor からの自己対局と初期局面からの通し対局に分ける。
# {
#   "責務": {"split_generation_counts": "総数を anchor 起点と初期局面起点の件数に割る"},
#   "処理": ["割合が 0 から 100 か検査する", "anchor 起点の件数を切り捨てで求める", "残りを初期局面起点にする"],
#   "引数": {"total": "生成する総数（0 以上）", "anchor_start_percent": "anchor 起点の割合（%）"},
#   "戻り値": {"counts": "(anchor 起点, 初期局面起点) の件数の組"},
#   "エラー": {"ValueError": "総数が負、または割合が 0 から 100 の範囲外の時"},
#   "補足": ["既定の割合は仮の値（#202）。実測後に定義する"]
# }
def split_generation_counts(total: int, anchor_start_percent: int = 70) -> tuple[int, int]:  # 仮の値: #202
    # 総数と割合の範囲を検査する
    if total < 0:
        raise ValueError("total は 0 以上が必要です")
    if not 0 <= anchor_start_percent <= 100:
        raise ValueError("anchor_start_percent は 0 から 100 が必要です")
    anchor_count = total * anchor_start_percent // 100
    return anchor_count, total - anchor_count


# 分岐 seed を決定的に作る（同じ入力には同じ seed）。
# {
#   "責務": {"derive_branch_seed": "基準 seed と分岐の識別子から、決定的な 64 bit の seed を作る"},
#   "処理": ["基準 seed・縄張り・anchor・分岐番号を区切り文字つきで連結する", "sha256 の先頭 8 バイトを整数にする"],
#   "引数": {
#     "base_seed": "基準の seed",
#     "territory_id": "縄張りの識別子",
#     "anchor_id": "anchor の識別子",
#     "branch_index": "分岐の番号"
#   },
#   "戻り値": {"seed": "0 以上 2^64 未満の seed"}
# }
def derive_branch_seed(base_seed: int, territory_id: str, anchor_id: str, branch_index: int) -> int:
    # 区切り文字 0x1f で連結し、曖昧な結合を防ぐ
    payload = "\x1f".join([str(base_seed), territory_id, anchor_id, str(branch_index)]).encode("utf-8")
    return int.from_bytes(hashlib.sha256(payload).digest()[:8], "big")


# 生成設定の内容から、決定的な設定ハッシュを作る。
# {
#   "責務": {"config_hash": "生成設定を正規化した JSON の sha256 を返す"},
#   "処理": ["キー順を揃えた JSON にする", "UTF-8 の bytes の sha256 を 16 進で返す"],
#   "引数": {"config": "生成設定の辞書（JSON にできる値だけ）"},
#   "戻り値": {"digest": "小文字の 16 進 64 桁"},
#   "エラー": {"TypeError": "JSON にできない値が含まれる時"}
# }
def config_hash(config: Mapping[str, object]) -> str:
    # キー順と空白を固定して、同じ設定が同じハッシュになるようにする
    text = json.dumps(config, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


# 比較する対象（定義のみ）。#202 の比較方法の一覧。
# {
#   "責務": {"BASELINE_COMPARISONS": "番犬ヌーヌーの比較対象の名前と内容を定義する"},
#   "補足": ["単に定跡ブックのおかげか、専門学習が効いたかを分けるための一覧"]
# }
BASELINE_COMPARISONS: tuple[str, ...] = (
    "全局面を通常学習した同じ基礎 architecture",
    "OpeningProvider だけを追加したもの",
    "番犬ヌーヌー",
    "縄張りの異なる番犬ヌーヌー同士",
)

# 評価指標の名前。Elo や勝率だけでは専門性を判定できないため、領域ごとに分ける。
# {
#   "責務": {"EVALUATION_METRICS": "番犬ヌーヌーの評価指標の名前を定義する"},
#   "補足": ["閾値は実測後に定義する（#202）"]
# }
EVALUATION_METRICS: tuple[str, ...] = (
    "in_territory_win_rate",
    "near_territory_win_rate",
    "out_of_territory_win_rate",
    "canonical_route_completion_rate",
    "opponent_deviation_response",
    "fallback_usage_rate",
    "territory_coverage",
    "branch_diversity",
    "unseen_branch_performance",
    "unseen_opponent_performance",
    "general_win_rate",
    "inference_time_and_memory",
)
