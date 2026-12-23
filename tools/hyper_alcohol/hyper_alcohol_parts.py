#!/usr/bin/env python3
"""ハイパーアルコールの部品（ゲーム非依存、標準ライブラリのみ、Issue #348）。

Issue #348 の数式（AlcoholConcentration、AdvancedKnightValue、OnigoroshiValue、
SurpriseDependency、RecoveryValue）と、RefutationMap・鬼殺し Family の制約・
Alcohol State の遷移規則を純粋関数と小さな値オブジェクトで実装します。
局面と着手は扱いません。将棋の局面 adapter、対局の実行、学習は後続の作業です。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from enum import Enum
from typing import Iterable


# 学習データと分岐の出所（provenance）。原典由来と AI 生成を区別するために使う。
# {
#   "責務": {"Provenance": "分岐や局面データの出所を表す"},
#   "補足": ["家族の内外は FAMILY_PROVENANCES で分ける", "KNOWN_CLASSICAL_DEFENSE と MODERN_ENGINE_REFUTATION は相手側の知識"]
# }
class Provenance(str, Enum):
    CLASSICAL_ONIGOROSHI = "CLASSICAL_ONIGOROSHI"
    KNOWN_CLASSICAL_DEFENSE = "KNOWN_CLASSICAL_DEFENSE"
    NEW_ONIGOROSHI = "NEW_ONIGOROSHI"
    ISHIDA_TRANSITION = "ISHIDA_TRANSITION"
    LONG_GAME_TRANSITION = "LONG_GAME_TRANSITION"
    MODERN_ENGINE_REFUTATION = "MODERN_ENGINE_REFUTATION"
    AI_REPAIRED_BRANCH = "AI_REPAIRED_BRANCH"
    RECOVERY = "RECOVERY"
    SECOND_ATTACK = "SECOND_ATTACK"
    DESCENDANT = "DESCENDANT"


# 鬼殺し Family（strategy_identity）の内側の出所。ここ以外の出所の手は identity 制約違反になる。
# {
#   "責務": {"FAMILY_PROVENANCES": "strategy_identity = 鬼殺しFamily に含まれる出所の集合"},
#   "補足": ["既知の受け（KNOWN_CLASSICAL_DEFENSE）と現代 AI の反駁（MODERN_ENGINE_REFUTATION）は対局相手側の知識なので含めない"]
# }
FAMILY_PROVENANCES = frozenset(
    {
        Provenance.CLASSICAL_ONIGOROSHI,
        Provenance.NEW_ONIGOROSHI,
        Provenance.ISHIDA_TRANSITION,
        Provenance.LONG_GAME_TRANSITION,
        Provenance.AI_REPAIRED_BRANCH,
        Provenance.RECOVERY,
        Provenance.SECOND_ATTACK,
        Provenance.DESCENDANT,
    }
)


# 攻めの濃度に応じた対局の段階（Alcohol State）。
# {
#   "責務": {"AlcoholState": "急襲の進行段階を表す"},
#   "補足": ["遷移可能な組み合わせは ALLOWED_TRANSITIONS で定める", "OUTSIDE は終端"]
# }
class AlcoholState(str, Enum):
    SOBER_SETUP = "SOBER_SETUP"
    FIRST_SHOT = "FIRST_SHOT"
    HIGH = "HIGH"
    HYPER = "HYPER"
    TRAP_TRIGGERED = "TRAP_TRIGGERED"
    RESISTED = "RESISTED"
    HANGOVER = "HANGOVER"
    SWITCH_DRINK = "SWITCH_DRINK"
    SECOND_ROUND = "SECOND_ROUND"
    DESCENDANT = "DESCENDANT"
    OUTSIDE = "OUTSIDE"


# Alcohol State の遷移表。表にない遷移は違反として扱う。
# {
#   "責務": {"ALLOWED_TRANSITIONS": "各状態から次に進める状態の集合"},
#   "補足": ["OUTSIDE は空集合（終端）", "同じ状態への遷移は含めない"]
# }
ALLOWED_TRANSITIONS: dict[AlcoholState, frozenset[AlcoholState]] = {
    AlcoholState.SOBER_SETUP: frozenset(
        {AlcoholState.FIRST_SHOT, AlcoholState.OUTSIDE}
    ),
    AlcoholState.FIRST_SHOT: frozenset(
        {AlcoholState.HIGH, AlcoholState.RESISTED, AlcoholState.OUTSIDE}
    ),
    AlcoholState.HIGH: frozenset(
        {
            AlcoholState.HYPER,
            AlcoholState.TRAP_TRIGGERED,
            AlcoholState.RESISTED,
            AlcoholState.OUTSIDE,
        }
    ),
    AlcoholState.HYPER: frozenset(
        {
            AlcoholState.TRAP_TRIGGERED,
            AlcoholState.RESISTED,
            AlcoholState.HANGOVER,
            AlcoholState.OUTSIDE,
        }
    ),
    AlcoholState.TRAP_TRIGGERED: frozenset(
        {
            AlcoholState.HYPER,
            AlcoholState.HANGOVER,
            AlcoholState.DESCENDANT,
            AlcoholState.OUTSIDE,
        }
    ),
    AlcoholState.RESISTED: frozenset(
        {AlcoholState.HANGOVER, AlcoholState.SWITCH_DRINK, AlcoholState.OUTSIDE}
    ),
    AlcoholState.HANGOVER: frozenset(
        {AlcoholState.SWITCH_DRINK, AlcoholState.SECOND_ROUND, AlcoholState.OUTSIDE}
    ),
    AlcoholState.SWITCH_DRINK: frozenset(
        {AlcoholState.SECOND_ROUND, AlcoholState.OUTSIDE}
    ),
    AlcoholState.SECOND_ROUND: frozenset(
        {
            AlcoholState.HIGH,
            AlcoholState.HYPER,
            AlcoholState.RESISTED,
            AlcoholState.HANGOVER,
            AlcoholState.OUTSIDE,
        }
    ),
    AlcoholState.DESCENDANT: frozenset(
        {AlcoholState.HIGH, AlcoholState.HYPER, AlcoholState.OUTSIDE}
    ),
    AlcoholState.OUTSIDE: frozenset(),
}


# 分岐の既知状態。REFUTED は既知の最善応手で反駁済みの枝（死んだ枝）を表す。
# {
#   "責務": {"BranchStatus": "分岐が既知の最善応手で反駁されたかを表す"},
#   "補足": ["REFUTED の枝は自己対局の対象にしない"]
# }
class BranchStatus(str, Enum):
    ALIVE = "ALIVE"
    REFUTED = "REFUTED"


# 相手が鬼殺しを知っているかの識別。
# {
#   "責務": {"IdentityMode": "対局相手が本体の identity を事前に知っているかを表す"},
#   "補足": ["HIDDEN_IDENTITY の情報は通常の matchmaking では事前に使わない"]
# }
class IdentityMode(str, Enum):
    OPEN_IDENTITY = "OPEN_IDENTITY"
    HIDDEN_IDENTITY = "HIDDEN_IDENTITY"


# 数値を 0 以上 1 以下の有限な実数として検査する。
# {
#   "責務": {"_require_unit": "入力値が [0, 1] の有限な実数であることを確かめる"},
#   "引数": {"name": "エラー文に出す引数名", "value": "検査する値"},
#   "戻り値": "検査を通った値（float）",
#   "エラー": ["値が有限でない、または [0, 1] の外なら ValueError"]
# }
def _require_unit(name: str, value: float) -> float:
    number = float(value)
    if not math.isfinite(number) or number < 0.0 or number > 1.0:
        raise ValueError(
            f"{name} は [0, 1] の有限な実数である必要があります: {value!r}"
        )
    return number


# 数値を有限な実数として検査する（範囲は問わない）。
# {
#   "責務": {"_require_finite": "入力値が有限な実数であることを確かめる"},
#   "引数": {"name": "エラー文に出す引数名", "value": "検査する値"},
#   "戻り値": "検査を通った値（float）",
#   "エラー": ["値が有限でなければ ValueError"]
# }
def _require_finite(name: str, value: float) -> float:
    number = float(value)
    if not math.isfinite(number):
        raise ValueError(f"{name} は有限な実数である必要があります: {value!r}")
    return number


# 攻めの濃度 AlcoholConcentration を求める（Issue #348 の式の和）。
# {
#   "責務": {"alcohol_concentration": "急襲の濃度を5つの成分の和として求める"},
#   "処理": ["各成分を [0, 1] で検査する", "成分の和を返す"],
#   "引数": {
#     "tactical_commitment": "戦術的な踏み込みの度合い",
#     "irreversible_attack_moves": "後戻りできない攻め手の度合い",
#     "sacrifice_amount": "捨てた駒の量（正規化済み）",
#     "king_exposure": "自玉の露出の度合い",
#     "knight_overextension": "桂の伸び過ぎの度合い"
#   },
#   "戻り値": "濃度（0 以上 5 以下の float）",
#   "補足": ["成分の重みは Issue の式どおり 1 とする", "高いほど爆発力と反駁リスクが高い"]
# }
def alcohol_concentration(
    *,
    tactical_commitment: float,
    irreversible_attack_moves: float,
    sacrifice_amount: float,
    king_exposure: float,
    knight_overextension: float,
) -> float:
    return (
        _require_unit("tactical_commitment", tactical_commitment)
        + _require_unit("irreversible_attack_moves", irreversible_attack_moves)
        + _require_unit("sacrifice_amount", sacrifice_amount)
        + _require_unit("king_exposure", king_exposure)
        + _require_unit("knight_overextension", knight_overextension)
    )


# 桂の価値 AdvancedKnightValue を求める（正の成分から負の成分を引く）。
# {
#   "責務": {"advanced_knight_value": "進出した桂の価値を正と負の成分の差で求める"},
#   "処理": ["正の成分（fork・支配・tempo・攻めの相乗）を足す", "負の成分（捕獲・退路なし・孤立）を引く"],
#   "引数": {
#     "fork_pressure": "両取りの圧力", "square_control": "利きの支配",
#     "tempo_gain": "手番の得", "attack_synergy": "攻めとの相乗効果",
#     "capture_risk": "取られる危険", "retreat_impossibility": "退路が無い度合い",
#     "stranded_probability": "桂が孤立する確率"
#   },
#   "戻り値": "桂の価値（float、負になりうる）",
#   "補足": ["正の4成分と負の3成分はすべて [0, 1]", "「桂馬の高跳び歩の餌食」を負の成分で表す"]
# }
def advanced_knight_value(
    *,
    fork_pressure: float,
    square_control: float,
    tempo_gain: float,
    attack_synergy: float,
    capture_risk: float,
    retreat_impossibility: float,
    stranded_probability: float,
) -> float:
    positive = (
        _require_unit("fork_pressure", fork_pressure)
        + _require_unit("square_control", square_control)
        + _require_unit("tempo_gain", tempo_gain)
        + _require_unit("attack_synergy", attack_synergy)
    )
    negative = (
        _require_unit("capture_risk", capture_risk)
        + _require_unit("retreat_impossibility", retreat_impossibility)
        + _require_unit("stranded_probability", stranded_probability)
    )
    return positive - negative


# 鬼殺しの総合価値 OnigoroshiValue を求める（BestResponseValue を必ず含む）。
# {
#   "責務": {"onigoroshi_value": "最善応手の下での価値に上振れと移行価値を加え、反駁リスクを引く"},
#   "処理": ["4成分をすべて有限な実数として検査する", "BestResponseValue + ExploitUpside + TransitionValue - RefutationRisk を返す"],
#   "引数": {
#     "best_response_value": "相手が最善応手を知っている前提の価値（必須）",
#     "exploit_upside": "相手の誤りによる上振れ",
#     "transition_value": "石田流や持久戦などへ移る価値",
#     "refutation_risk": "反駁される危険"
#   },
#   "戻り値": "総合価値（float）",
#   "エラー": ["best_response_value を省略すると TypeError（キーワード引数は必須）", "値が有限でなければ ValueError"],
#   "補足": ["best_response_value を省略できない作りにして、対策済み相手の評価を外さない"]
# }
def onigoroshi_value(
    *,
    best_response_value: float,
    exploit_upside: float,
    transition_value: float,
    refutation_risk: float,
) -> float:
    return (
        _require_finite("best_response_value", best_response_value)
        + _require_finite("exploit_upside", exploit_upside)
        + _require_finite("transition_value", transition_value)
        - _require_finite("refutation_risk", refutation_risk)
    )


# 奇襲への依存度 SurpriseDependency を求める。
# {
#   "責務": {"surprise_dependency": "非公開の相手に対する勝率と公開の相手に対する勝率の差を求める"},
#   "処理": ["両勝率を [0, 1] で検査する", "WinRate(hidden) - WinRate(open) を返す"],
#   "引数": {"win_rate_hidden": "HIDDEN_IDENTITY の勝率", "win_rate_open": "OPEN_IDENTITY の勝率"},
#   "戻り値": "依存度（-1 以上 1 以下の float。正なら奇襲に頼っている）",
#   "補足": ["完成条件は OPEN_IDENTITY で戦えることなので、この差は小さいほど良い"]
# }
def surprise_dependency(*, win_rate_hidden: float, win_rate_open: float) -> float:
    return _require_unit("win_rate_hidden", win_rate_hidden) - _require_unit(
        "win_rate_open", win_rate_open
    )


# 攻めが止まった後の回収の価値 RecoveryValue を求める。
# {
#   "責務": {"recovery_value": "攻めが止まった後の回収の価値を求める"},
#   "処理": ["正の成分（生存・移行の質・補償・将来の攻め）を足す", "永続的な構造損失を引く"],
#   "引数": {
#     "survival": "生存", "transition_quality": "移行の質", "compensation": "補償",
#     "future_attack": "将来の攻め", "permanent_structure_loss": "永続的な構造損失"
#   },
#   "戻り値": "回収価値（float）",
#   "補足": ["すべての成分は [0, 1]"]
# }
def recovery_value(
    *,
    survival: float,
    transition_quality: float,
    compensation: float,
    future_attack: float,
    permanent_structure_loss: float,
) -> float:
    positive = (
        _require_unit("survival", survival)
        + _require_unit("transition_quality", transition_quality)
        + _require_unit("compensation", compensation)
        + _require_unit("future_attack", future_attack)
    )
    return positive - _require_unit(
        "permanent_structure_loss", permanent_structure_loss
    )


# 分岐の記録。出所（provenance）を持つ、ゲーム非依存の値。
# {
#   "責務": {"Branch": "分岐の識別子と出所を保持する"},
#   "フィールド": {"branch_id": "分岐の識別子（空文字は不可）", "provenance": "出所"},
#   "補足": ["局面や手順は持たない（将棋の adapter は後続）"]
# }
@dataclass(frozen=True)
class Branch:
    branch_id: str
    provenance: Provenance

    # 分岐の識別子を検査する。
    # {
    #   "責務": {"__post_init__": "分岐の識別子が空でないことを確かめる"},
    #   "エラー": ["識別子が空、または空白だけなら ValueError"]
    # }
    def __post_init__(self) -> None:
        if not self.branch_id or not self.branch_id.strip():
            raise ValueError("branch_id は空でない文字列である必要があります")
        if not isinstance(self.provenance, Provenance):
            raise ValueError(
                f"provenance は Provenance である必要があります: {self.provenance!r}"
            )


# 分岐の反駁状態を管理する RefutationMap。死んだ枝を自己対局の対象から外す。
# {
#   "責務": {"RefutationMap": "分岐ごとの反駁状態と既知の最善応手を管理する"},
#   "処理": ["分岐を登録する", "既知の最善応手で反駁する", "自己対局の対象から反駁済みの枝を除く", "反駁の被覆率を求める"],
#   "フィールド": {"_branches": "識別子から分岐への対応", "_defenses": "反駁済み分岐から既知の最善応手への対応"},
#   "副作用": ["登録と反駁で内部の辞書を変える"],
#   "エラー": ["重複登録、未登録の分岐、空の応手は ValueError"]
# }
class RefutationMap:
    # 空の RefutationMap を作る。
    # {
    #   "責務": {"__init__": "分岐と反駁の記録を空で始める"},
    #   "副作用": ["内部の辞書を作る"]
    # }
    def __init__(self) -> None:
        self._branches: dict[str, Branch] = {}
        self._defenses: dict[str, str] = {}

    # 分岐を登録する。
    # {
    #   "責務": {"add_branch": "分岐を登録する"},
    #   "引数": {"branch": "登録する分岐"},
    #   "副作用": ["内部の辞書に追加する"],
    #   "エラー": ["同じ識別子が既にあれば ValueError"]
    # }
    def add_branch(self, branch: Branch) -> None:
        if branch.branch_id in self._branches:
            raise ValueError(f"分岐が重複しています: {branch.branch_id}")
        self._branches[branch.branch_id] = branch

    # 分岐を既知の最善応手で反駁済みにする。
    # {
    #   "責務": {"refute": "分岐を既知の最善応手で反駁済み（死んだ枝）にする"},
    #   "引数": {"branch_id": "反駁される分岐", "known_best_defense": "既知の最善応手（空は不可）"},
    #   "副作用": ["内部の反駁の辞書に追加する"],
    #   "エラー": ["未登録の分岐、または空の応手は ValueError"]
    # }
    def refute(self, branch_id: str, known_best_defense: str) -> None:
        self._require_known(branch_id)
        if not known_best_defense or not known_best_defense.strip():
            raise ValueError("known_best_defense は空でない文字列である必要があります")
        self._defenses[branch_id] = known_best_defense

    # 分岐の反駁状態を返す。
    # {
    #   "責務": {"status": "分岐が反駁済みかを返す"},
    #   "引数": {"branch_id": "調べる分岐"},
    #   "戻り値": "BranchStatus",
    #   "エラー": ["未登録の分岐は ValueError"]
    # }
    def status(self, branch_id: str) -> BranchStatus:
        self._require_known(branch_id)
        if branch_id in self._defenses:
            return BranchStatus.REFUTED
        return BranchStatus.ALIVE

    # 自己対局の対象になる分岐（生きている枝）だけを残す。
    # {
    #   "責務": {"selfplay_targets": "反駁済みの枝を除いた分岐の識別子を、順序を保って返す"},
    #   "引数": {"branch_ids": "候補の分岐の識別子"},
    #   "戻り値": "生きている分岐の識別子の list",
    #   "エラー": ["未登録の分岐が含まれれば ValueError"]
    # }
    def selfplay_targets(self, branch_ids: Iterable[str]) -> list[str]:
        targets: list[str] = []
        for branch_id in branch_ids:
            if self.status(branch_id) is BranchStatus.ALIVE:
                targets.append(branch_id)
        return targets

    # 反駁の被覆率（反駁済みの分岐数 / 登録数）を求める。
    # {
    #   "責務": {"coverage": "登録した分岐のうち反駁済みの割合を求める"},
    #   "戻り値": "0 以上 1 以下の float（分岐が無ければ 0.0）"
    # }
    def coverage(self) -> float:
        if not self._branches:
            return 0.0
        return len(self._defenses) / len(self._branches)

    # 分岐が登録されているかを確かめ、無ければ ValueError にする。
    # {
    #   "責務": {"_require_known": "分岐の識別子が登録済みであることを確かめる"},
    #   "引数": {"branch_id": "調べる分岐の識別子"},
    #   "エラー": ["未登録なら ValueError"]
    # }
    def _require_known(self, branch_id: str) -> None:
        if branch_id not in self._branches:
            raise ValueError(f"未登録の分岐です: {branch_id}")


# 手の出所が鬼殺し Family の内側かを確かめ、外なら ValueError にする（identity 制約）。
# {
#   "責務": {"check_identity": "手の分岐の出所が strategy_identity = 鬼殺しFamily の内側かを確かめる"},
#   "引数": {"provenance": "手が属する分岐の出所"},
#   "エラー": ["Family の外なら ValueError（制約違反）"],
#   "副作用": ["なし"]
# }
def check_identity(provenance: Provenance) -> None:
    if provenance not in FAMILY_PROVENANCES:
        raise ValueError(
            f"鬼殺し Family の外の出所です（identity 制約違反）: {provenance.value}"
        )


# Alcohol State の進行を記録し、表にない遷移を拒否する。
# {
#   "責務": {"AlcoholTracker": "急襲の段階の進行を記録し、遷移規則に従って検査する"},
#   "フィールド": {"_state": "現在の段階", "_history": "通った段階の順序"},
#   "補足": ["OUTSIDE に入ると以後は進めない"]
# }
class AlcoholTracker:
    # 指定の段階から追跡を始める。
    # {
    #   "責務": {"__init__": "開始段階を設定する"},
    #   "引数": {"start": "開始段階（既定は SOBER_SETUP）"}
    # }
    def __init__(self, start: AlcoholState = AlcoholState.SOBER_SETUP) -> None:
        self._state = start
        self._history: list[AlcoholState] = [start]

    # 現在の段階を返す。
    # {
    #   "責務": {"state": "現在の段階を返す"},
    #   "戻り値": "AlcoholState"
    # }
    @property
    def state(self) -> AlcoholState:
        return self._state

    # 通った段階の順序の写しを返す。
    # {
    #   "責務": {"history": "開始からの段階の列を返す"},
    #   "戻り値": "AlcoholState の tuple"
    # }
    @property
    def history(self) -> tuple[AlcoholState, ...]:
        return tuple(self._history)

    # 次の段階へ進める。表にない遷移は拒否する。
    # {
    #   "責務": {"advance": "遷移表に従って次の段階へ進める"},
    #   "引数": {"to": "進める先の段階"},
    #   "副作用": ["現在の段階と履歴を更新する"],
    #   "エラー": ["遷移表にない遷移は ValueError"]
    # }
    def advance(self, to: AlcoholState) -> None:
        if to not in ALLOWED_TRANSITIONS[self._state]:
            raise ValueError(f"許されない遷移です: {self._state.value} -> {to.value}")
        self._state = to
        self._history.append(to)
