#!/usr/bin/env python3
"""エッグラ銀行の借金台帳・融資判定・返済配分（ゲーム非依存、標準ライブラリのみ）。

局面と手は扱わず、損失・返済見込み・手数などの数値だけを入力にします。
台帳は不変（frozen）で、更新は新しい台帳を返します。候補の判定（preview）は台帳を変えません。
数値（利率・上限・閾値）は EggraBankPolicy に既定値として置き、#389 で仮の値と示します。
将棋の探索への接続は後続の作業で行います（doc/ai/eggra_bank/EGGRA_BANK_V1.md の残りを参照）。
"""

from __future__ import annotations

import math
from collections.abc import Mapping
from dataclasses import dataclass, field, replace
from enum import Enum

# 金額の比較で使う許容誤差。浮動小数の誤差で残高が 0 でないと判定されないようにする。
EPS = 1e-9


# 借金の種類。単位は揃えず、呼び出し側が正規化した借金単位の数値を渡す。
# {
#   "責務": {"DebtType": "借金が何の損失かを表す種類"},
#   "補足": ["種類ごとの利率は EggraBankPolicy.interest_rates で与える"]
# }
class DebtType(str, Enum):
    MATERIAL = "Material"
    TEMPO = "Tempo"
    KING_SAFETY = "KingSafety"
    SPACE = "Space"
    MOBILITY = "Mobility"
    STRUCTURE = "Structure"
    INITIATIVE = "Initiative"


# 返済源。なぜ返せると見込んだかの記録で、v1 の判定には使わない。
# {
#   "責務": {"RepaymentSource": "返済の見込みの根拠となる出来事の種類を表す"},
#   "補足": ["v1 は記録だけに使い、返済の検出には使わない"]
# }
class RepaymentSource(str, Enum):
    MATERIAL_RECOVERY = "MaterialRecovery"
    PROMOTION_GAIN = "PromotionGain"
    KING_ATTACK_GAIN = "KingAttackGain"
    BREAKTHROUGH_GAIN = "BreakthroughGain"
    INITIATIVE_CONVERSION = "InitiativeConversion"
    FORCED_SEQUENCE_GAIN = "ForcedSequenceGain"


# 借金の状態。OPEN は満期前、DELINQUENT は満期超過、DEFAULT は不履行、CLOSED は全額返済。
# {
#   "責務": {"DebtStatus": "借金が返済の途中のどこにあるかを表す状態"},
#   "補足": ["CLOSED と DEFAULT は終端で、以後は返済を受けない"]
# }
class DebtStatus(str, Enum):
    OPEN = "OPEN"
    CLOSED = "CLOSED"
    DELINQUENT = "DELINQUENT"
    DEFAULT = "DEFAULT"


# 台帳の履歴（telemetry）に残す出来事の種類。
# {
#   "責務": {"LedgerEventKind": "台帳に記録する出来事の種類を表す"},
#   "補足": ["REFINANCED と DEBT_SPIRAL は後続の作業で追加する"]
# }
class LedgerEventKind(str, Enum):
    LOAN_ISSUED = "LOAN_ISSUED"
    PAYMENT = "PAYMENT"
    FULLY_REPAID = "FULLY_REPAID"
    DELINQUENT = "DELINQUENT"
    DEFAULT = "DEFAULT"


# 融資判定の理由。判定の順に、最初に当たった理由を返す。
# {
#   "責務": {"LoanReason": "融資を承認または却下した理由を表す"},
#   "補足": ["判定の順は preview_loan の処理に従う"]
# }
class LoanReason(str, Enum):
    APPROVED = "APPROVED"
    INVALID_PRINCIPAL = "INVALID_PRINCIPAL"
    OPEN_LIMIT = "OPEN_LIMIT"
    CREDIT_LIMIT = "CREDIT_LIMIT"
    LOW_CREDIT = "LOW_CREDIT"
    HIGH_DEFAULT_RISK = "HIGH_DEFAULT_RISK"


# 種類ごとの既定の利率。Space は低く、KingSafety は高くする（仮の値。#389）。
# {
#   "責務": {"DEFAULT_INTEREST_RATES": "借金の種類ごとの既定の利率を与える"},
#   "補足": ["値は仮の値で、実測後に定義する（#389）"]
# }
DEFAULT_INTEREST_RATES: Mapping[DebtType, float] = {
    DebtType.MATERIAL: 0.08,  # 仮の値（#389）
    DebtType.TEMPO: 0.12,  # 仮の値（#389）
    DebtType.KING_SAFETY: 0.25,  # 仮の値（#389）
    DebtType.SPACE: 0.05,  # 仮の値（#389）
    DebtType.MOBILITY: 0.10,  # 仮の値（#389）
    DebtType.STRUCTURE: 0.10,  # 仮の値（#389）
    DebtType.INITIATIVE: 0.12,  # 仮の値（#389）
}


# 返済計画。返済見込み額・見込み手数・確からしさを持つ値。
# {
#   "責務": {"RepaymentPlan": "借金を返す見込みの額・時期・確からしさを保持する"},
#   "フィールド": {
#     "source": "返済源（RepaymentSource）",
#     "expected_repayment": "返済見込み額（0 以上）",
#     "expected_maturity_ply": "返済の見込み手数（記録用。v1 の判定には使わない）",
#     "confidence": "返済の確からしさ（0 から 1）"
#   },
#   "エラー": {"ValueError": "返済見込み額が負、または確からしさが 0 から 1 の外"},
#   "補足": ["値の範囲は生成時に検査する"]
# }
@dataclass(frozen=True)
class RepaymentPlan:
    source: RepaymentSource
    expected_repayment: float
    expected_maturity_ply: int
    confidence: float

    # {
    #   "責務": {"__post_init__": "返済計画の値の範囲を検査する"},
    #   "処理": ["返済見込み額が 0 以上か確かめる", "確からしさが 0 から 1 か確かめる"],
    #   "副作用": {},
    #   "エラー": {"ValueError": "範囲外の値を渡した"}
    # }
    def __post_init__(self) -> None:
        # 返済見込み額は負にしない
        if not (
            math.isfinite(self.expected_repayment) and self.expected_repayment >= 0
        ):
            raise ValueError(
                "expected_repayment は 0 以上の有限な値である必要があります"
            )
        # 確からしさは 0 から 1 の範囲に限る
        if not (0.0 <= self.confidence <= 1.0):
            raise ValueError("confidence は 0 から 1 の範囲である必要があります")


# 借金 1 件。元本・利率・満期・残高・状態・返済計画を保持する。
# {
#   "責務": {"DebtEntry": "帳簿に載る借金 1 件の状態を保持し、値の範囲を検査する"},
#   "フィールド": {
#     "debt_id": "借金の識別子（台帳が D1、D2 の順に付ける）",
#     "debt_type": "借金の種類（DebtType）",
#     "principal": "元本（0 より大きい）",
#     "interest_rate": "利率（0 以上）",
#     "issued_ply": "発行した手数",
#     "maturity_ply": "満期の手数（発行手数より大きい）",
#     "balance_ply": "残高を確定した手数（発行時は発行手数）",
#     "outstanding": "balance_ply 時点の未返済残高（利息込み）",
#     "status": "借金の状態（DebtStatus）",
#     "plan": "返済計画（RepaymentPlan）"
#   },
#   "エラー": {"ValueError": "元本・満期・残高・利率の範囲が不正"},
#   "補足": ["残高は利息を含み、必要返済額は required_repayment で求める"]
# }
@dataclass(frozen=True)
class DebtEntry:
    debt_id: str
    debt_type: DebtType
    principal: float
    interest_rate: float
    issued_ply: int
    maturity_ply: int
    balance_ply: int
    outstanding: float
    status: DebtStatus
    plan: RepaymentPlan

    # {
    #   "責務": {"__post_init__": "借金の値の範囲と手数の順序を検査する"},
    #   "処理": ["元本が 0 より大きいか確かめる", "利率と残高が 0 以上か確かめる", "満期が発行手数より後か確かめる"],
    #   "副作用": {},
    #   "エラー": {"ValueError": "範囲外の値、または手数の順序が不正"}
    # }
    def __post_init__(self) -> None:
        # 元本は 0 より大きい（0 以下の借金は無い）
        if not (math.isfinite(self.principal) and self.principal > 0):
            raise ValueError("principal は 0 より大きい有限な値である必要があります")
        # 利率と残高は負にしない
        if not (math.isfinite(self.interest_rate) and self.interest_rate >= 0):
            raise ValueError("interest_rate は 0 以上の有限な値である必要があります")
        if not (math.isfinite(self.outstanding) and self.outstanding >= 0):
            raise ValueError("outstanding は 0 以上の有限な値である必要があります")
        # 満期は発行より後、残高の確定は発行より後
        if self.maturity_ply <= self.issued_ply:
            raise ValueError("maturity_ply は issued_ply より大きい必要があります")
        if self.balance_ply < self.issued_ply:
            raise ValueError("balance_ply は issued_ply 以上である必要があります")


# 台帳の出来事 1 件。telemetry として履歴に残す。
# {
#   "責務": {"LedgerEvent": "台帳で起きた出来事を 1 件記録する"},
#   "フィールド": {
#     "ply": "出来事が起きた手数",
#     "kind": "出来事の種類（LedgerEventKind）",
#     "debt_id": "対象の借金の識別子",
#     "amount": "金額（返済額・残高など）"
#   }
# }
@dataclass(frozen=True)
class LedgerEvent:
    ply: int
    kind: LedgerEventKind
    debt_id: str
    amount: float


# 帳簿。借金の一覧と出来事の履歴を持つ不変の値。更新は新しい台帳を返す。
# {
#   "責務": {"DebtLedger": "借金の一覧と出来事の履歴を不変に保持する"},
#   "フィールド": {
#     "entries": "借金の一覧（発行順の tuple）",
#     "events": "出来事の履歴（発生順の tuple）",
#     "next_number": "次に付ける借金の番号"
#   },
#   "補足": ["candidate の評価で台帳を変えない。実際に選ばれた手だけを発行する（#378）"]
# }
@dataclass(frozen=True)
class DebtLedger:
    entries: tuple[DebtEntry, ...] = ()
    events: tuple[LedgerEvent, ...] = ()
    next_number: int = 1


# 融資の候補。新しく発行する借金の案。
# {
#   "責務": {"LoanCandidate": "融資の候補 1 件の入力値を保持し、範囲を検査する"},
#   "フィールド": {
#     "debt_type": "借金の種類",
#     "principal": "元本（0 以上。0 は INVALID_PRINCIPAL で却下）",
#     "maturity_ply": "満期の手数",
#     "plan": "返済計画（RepaymentPlan）",
#     "default_risk": "不履行の危険度（0 から 1）",
#     "stability": "局面の安定度（0 から 1）。与信上限の計算に使う"
#   },
#   "エラー": {"ValueError": "元本が負、または危険度・安定度が 0 から 1 の外"}
# }
@dataclass(frozen=True)
class LoanCandidate:
    debt_type: DebtType
    principal: float
    maturity_ply: int
    plan: RepaymentPlan
    default_risk: float
    stability: float

    # {
    #   "責務": {"__post_init__": "融資候補の値の範囲を検査する"},
    #   "処理": ["元本が 0 以上か確かめる", "危険度と安定度が 0 から 1 か確かめる"],
    #   "副作用": {},
    #   "エラー": {"ValueError": "範囲外の値を渡した"}
    # }
    def __post_init__(self) -> None:
        # 元本は負にしない（0 は preview で INVALID_PRINCIPAL になる）
        if not (math.isfinite(self.principal) and self.principal >= 0):
            raise ValueError("principal は 0 以上の有限な値である必要があります")
        if not (0.0 <= self.default_risk <= 1.0):
            raise ValueError("default_risk は 0 から 1 の範囲である必要があります")
        if not (0.0 <= self.stability <= 1.0):
            raise ValueError("stability は 0 から 1 の範囲である必要があります")


# 方針（数値）。利率・与信・閾値・猶予をまとめる。値は仮の値（#389）。
# {
#   "責務": {"EggraBankPolicy": "融資判定と利息・不履行の数値を保持する"},
#   "フィールド": {
#     "interest_rates": "借金の種類ごとの利率",
#     "credit_base_limit": "与信の基準額（安定度を掛ける前の値）",
#     "credit_max_limit": "与信の上限額",
#     "credit_floor_base": "この基準評価以下では与信を 0 にする",
#     "min_credit_score": "承認に必要な信用度の下限",
#     "max_default_risk": "承認できる不履行の危険度の上限",
#     "max_open_debts": "未返済の借金の件数の上限",
#     "default_grace_ply": "満期超過後に不履行になるまでの猶予手数",
#     "existing_debt_weight": "未返済残高 1 単位あたりの評価の減点",
#     "default_penalty_weight": "不履行残高と危険度 1 単位あたりの減点",
#     "new_default_weight": "新しい融資の危険度 1 単位あたりの減点",
#     "loan_bonus_cap": "融資による評価の補正の上限"
#   },
#   "補足": ["数値は仮の値で、#389 の実測後に定義する"]
# }
@dataclass(frozen=True)
class EggraBankPolicy:
    interest_rates: Mapping[DebtType, float] = field(
        default_factory=lambda: dict(DEFAULT_INTEREST_RATES)
    )
    credit_base_limit: float = 10.0  # 仮の値（#389）
    credit_max_limit: float = 20.0  # 仮の値（#389）
    credit_floor_base: float = 0.0  # 仮の値（#389）
    min_credit_score: float = 1.0  # 仮の値（#389）
    max_default_risk: float = 0.3  # 仮の値（#389）
    max_open_debts: int = 8  # 仮の値（#389）
    default_grace_ply: int = 4  # 仮の値（#389）
    existing_debt_weight: float = 0.5  # 仮の値（#389）
    default_penalty_weight: float = 1.0  # 仮の値（#389）
    new_default_weight: float = 1.0  # 仮の値（#389）
    loan_bonus_cap: float = 2.0  # 仮の値（#389）


# 融資判定の結果。承認の有無・理由と、判定に使った数値を持つ。
# {
#   "責務": {"LoanDecision": "融資の判定結果と判定に使った数値を保持する"},
#   "フィールド": {
#     "approved": "承認したか",
#     "reason": "判定の理由（LoanReason）",
#     "principal": "候補の元本",
#     "required_at_maturity": "満期時点の必要返済額",
#     "credit_score": "信用度（確からしさ × 返済見込み ÷ 必要返済額）",
#     "loan_value": "融資の採算（返済見込み − 必要返済額 − 不履行の減点）",
#     "credit_limit": "この局面の与信上限",
#     "exposure": "判定時点の未返済残高の合計",
#     "default_risk": "候補の不履行の危険度"
#   }
# }
@dataclass(frozen=True)
class LoanDecision:
    approved: bool
    reason: LoanReason
    principal: float
    required_at_maturity: float
    credit_score: float
    loan_value: float
    credit_limit: float
    exposure: float
    default_risk: float


# 種類の利率を方針から取り出す。未定義の種類は例外にする。
# {
#   "責務": {"_rate_of": "借金の種類の利率を方針から取り出す"},
#   "引数": {"debt_type": "借金の種類", "policy": "方針（EggraBankPolicy）"},
#   "戻り値": {"rate": "利率（0 以上）"},
#   "エラー": {"KeyError": "方針に種類の利率が無い"}
# }
def _rate_of(debt_type: DebtType, policy: EggraBankPolicy) -> float:
    # 利率の表に無い種類は、黙って 0 にせず例外にする
    rate = policy.interest_rates[debt_type]
    if not (math.isfinite(rate) and rate >= 0):
        raise ValueError("利率は 0 以上の有限な値である必要があります")
    return float(rate)


# 指定した手数での必要返済額を求める。残高を確定した手数からの単利で増える。
# {
#   "責務": {"required_repayment": "借金の指定手数での必要返済額を求める"},
#   "処理": ["確定手数から指定手数までの経過を求める", "残高に単利を掛けて必要返済額を求める"],
#   "引数": {"entry": "借金 1 件", "ply": "判定する手数（確定手数以上）"},
#   "戻り値": {"required": "必要返済額（0 以上）"},
#   "エラー": {"ValueError": "指定手数が確定手数より前"},
#   "補足": ["利息は単利。残高は返済ごとに確定し直す"]
# }
def required_repayment(entry: DebtEntry, ply: int) -> float:
    # 確定より前の手数では利息が定まらないため拒否する
    if ply < entry.balance_ply:
        raise ValueError("ply は balance_ply 以上である必要があります")
    elapsed = ply - entry.balance_ply
    return entry.outstanding * (1.0 + entry.interest_rate * elapsed)


# 指定した手数での未返済残高の合計（OPEN と DELINQUENT のみ）を求める。
# {
#   "責務": {"total_exposure": "未返済の借金の必要返済額の合計を求める"},
#   "処理": ["OPEN と DELINQUENT の借金を選ぶ", "指定手数での必要返済額を足し合わせる"],
#   "引数": {"ledger": "台帳", "ply": "判定する手数"},
#   "戻り値": {"exposure": "未返済残高の合計"},
#   "補足": ["DEFAULT と CLOSED は含めない"]
# }
def total_exposure(ledger: DebtLedger, ply: int) -> float:
    total = 0.0
    for entry in ledger.entries:
        # 返済の途中の借金だけを与信の対象にする
        if (
            entry.status in (DebtStatus.OPEN, DebtStatus.DELINQUENT)
            and entry.outstanding > EPS
        ):
            total += required_repayment(entry, ply)
    return total


# 未返済の借金の件数を数える（OPEN と DELINQUENT、残高がある借金）。
# {
#   "責務": {"open_count": "未返済の借金の件数を数える"},
#   "引数": {"ledger": "台帳"},
#   "戻り値": {"count": "未返済の件数"}
# }
def open_count(ledger: DebtLedger) -> int:
    count = 0
    for entry in ledger.entries:
        if (
            entry.status in (DebtStatus.OPEN, DebtStatus.DELINQUENT)
            and entry.outstanding > EPS
        ):
            count += 1
    return count


# 局面の安定度と基準評価から与信上限を求める。基準評価が低いと 0 にする。
# {
#   "責務": {"credit_limit": "基準評価と安定度から与信上限を求める"},
#   "処理": ["基準評価が与信の下限以下なら 0 を返す", "基準額に安定度を掛け、上限で頭打ちにする"],
#   "引数": {"policy": "方針", "base_value": "基準の評価値（返済を含まない）", "stability": "安定度（0 から 1）"},
#   "戻り値": {"limit": "与信上限（0 以上）"},
#   "補足": ["数値は仮の値（#389）"]
# }
def credit_limit(policy: EggraBankPolicy, base_value: float, stability: float) -> float:
    # 基準評価が下限以下の局面では、新しい借金を認めない
    if base_value <= policy.credit_floor_base:
        return 0.0
    return min(policy.credit_max_limit, policy.credit_base_limit * stability)


# 候補の融資を判定する。台帳は変えず、判定結果だけを返す。
# {
#   "責務": {"preview_loan": "融資候補を判定し、台帳を変えずに結果を返す"},
#   "処理": ["満期時点の必要返済額・信用度・融資の採算を求める", "件数上限・与信上限・信用度・危険度の順に判定する", "全て通れば承認する"],
#   "引数": {
#     "ledger": "台帳（変えない）",
#     "candidate": "融資候補（LoanCandidate）",
#     "policy": "方針",
#     "ply": "発行する手数",
#     "base_value": "基準の評価値（返済を含まない）"
#   },
#   "戻り値": {"decision": "判定結果（LoanDecision）"},
#   "エラー": {"ValueError": "満期が発行手数より後でない、または利率が不正"},
#   "補足": ["候補の評価で台帳を変えない（#378）", "判定の順は仕様書の融資判定に従う"]
# }
def preview_loan(
    ledger: DebtLedger,
    candidate: LoanCandidate,
    policy: EggraBankPolicy,
    ply: int,
    base_value: float,
) -> LoanDecision:
    # 満期は発行より後でなければ利息が定まらない
    if candidate.maturity_ply <= ply:
        raise ValueError("maturity_ply は発行手数より大きい必要があります")
    rate = _rate_of(candidate.debt_type, policy)
    # 満期時点の必要返済額（単利）
    required = candidate.principal * (1.0 + rate * (candidate.maturity_ply - ply))
    expected = candidate.plan.expected_repayment
    credit_score = (
        candidate.plan.confidence * expected / required if required > 0 else 0.0
    )
    # 不履行の危険度に応じた減点を、融資の採算から引く
    default_penalty = (
        candidate.default_risk * candidate.principal * policy.default_penalty_weight
    )
    loan_value = expected - required - default_penalty
    limit = credit_limit(policy, base_value, candidate.stability)
    exposure = total_exposure(ledger, ply)

    # 判定の順に、最初に当たった理由で却下する
    if candidate.principal <= 0:
        reason = LoanReason.INVALID_PRINCIPAL
    elif open_count(ledger) >= policy.max_open_debts:
        reason = LoanReason.OPEN_LIMIT
    elif exposure + candidate.principal > limit:
        reason = LoanReason.CREDIT_LIMIT
    elif credit_score < policy.min_credit_score:
        reason = LoanReason.LOW_CREDIT
    elif candidate.default_risk > policy.max_default_risk:
        reason = LoanReason.HIGH_DEFAULT_RISK
    else:
        reason = LoanReason.APPROVED

    return LoanDecision(
        approved=reason is LoanReason.APPROVED,
        reason=reason,
        principal=candidate.principal,
        required_at_maturity=required,
        credit_score=credit_score,
        loan_value=loan_value,
        credit_limit=limit,
        exposure=exposure,
        default_risk=candidate.default_risk,
    )


# 融資を判定し、承認された時だけ新しい借金を台帳に発行する。却下時は台帳をそのまま返す。
# {
#   "責務": {"issue_loan": "承認された融資だけを台帳に発行する"},
#   "処理": ["preview_loan で判定する", "却下なら元の台帳を返す", "承認なら借金を 1 件追加し、発行の出来事を記録する"],
#   "引数": {
#     "ledger": "台帳（変えない）",
#     "candidate": "融資候補（LoanCandidate）",
#     "policy": "方針",
#     "ply": "発行する手数",
#     "base_value": "基準の評価値"
#   },
#   "戻り値": {"decision": "判定結果（LoanDecision）", "ledger": "発行後の新しい台帳"},
#   "副作用": {"台帳": "承認時だけ新しい台帳を作る（元の台帳は変えない）"},
#   "補足": ["選ばれた手だけで呼ぶ（candidate の評価では呼ばない）"]
# }
def issue_loan(
    ledger: DebtLedger,
    candidate: LoanCandidate,
    policy: EggraBankPolicy,
    ply: int,
    base_value: float,
) -> tuple[LoanDecision, DebtLedger]:
    decision = preview_loan(ledger, candidate, policy, ply, base_value)
    # 却下なら帳簿を変えない
    if not decision.approved:
        return decision, ledger

    rate = _rate_of(candidate.debt_type, policy)
    # 借金の識別子は台帳の番号から決定的に付ける
    entry = DebtEntry(
        debt_id=f"D{ledger.next_number}",
        debt_type=candidate.debt_type,
        principal=candidate.principal,
        interest_rate=rate,
        issued_ply=ply,
        maturity_ply=candidate.maturity_ply,
        balance_ply=ply,
        outstanding=candidate.principal,
        status=DebtStatus.OPEN,
        plan=candidate.plan,
    )
    event = LedgerEvent(
        ply=ply,
        kind=LedgerEventKind.LOAN_ISSUED,
        debt_id=entry.debt_id,
        amount=candidate.principal,
    )
    new_ledger = DebtLedger(
        entries=ledger.entries + (entry,),
        events=ledger.events + (event,),
        next_number=ledger.next_number + 1,
    )
    return decision, new_ledger


# 返済額を利率の高い借金から順に配分する。配分の合計は返済額を超えない。
# {
#   "責務": {"apply_repayment": "返済額を決定的な順で借金に配分し、新しい台帳を返す"},
#   "処理": [
#     "返済できる借金（OPEN と DELINQUENT、残高あり）を利率の降順、発行手数の昇順、識別子の昇順に並べる",
#     "各借金に必要返済額まで充当し、余りを次の借金へ回す",
#     "全額なら CLOSED にして FULLY_REPAID を記録し、一部なら残高を確定し直す"
#   ],
#   "引数": {"ledger": "台帳（変えない）", "ply": "返済する手数", "amount": "返済額（0 以上）"},
#   "戻り値": {"ledger": "返済後の新しい台帳", "paid": "実際に配分した額"},
#   "エラー": {"ValueError": "返済額が負、または手数が残高の確定より前"},
#   "補足": ["DEFAULT と CLOSED は返済を受けない（v1 の仕様）"]
# }
def apply_repayment(
    ledger: DebtLedger, ply: int, amount: float
) -> tuple[DebtLedger, float]:
    if not (math.isfinite(amount) and amount >= 0):
        raise ValueError("amount は 0 以上の有限な値である必要があります")

    entries = list(ledger.entries)
    events = list(ledger.events)
    index_of = {entry.debt_id: i for i, entry in enumerate(entries)}

    # 利率の高い順、次に発行の早い順、最後に識別子の順で並べ、配分を決定的にする
    targets = sorted(
        (
            entry
            for entry in entries
            if entry.status in (DebtStatus.OPEN, DebtStatus.DELINQUENT)
            and entry.outstanding > EPS
        ),
        key=lambda entry: (-entry.interest_rate, entry.issued_ply, entry.debt_id),
    )

    remaining = float(amount)
    for target in targets:
        if remaining <= 0:
            break
        # 必要返済額まで充当する。余りは次の借金へ回す
        due = required_repayment(target, ply)
        pay = min(remaining, due)
        remaining -= pay
        i = index_of[target.debt_id]
        events.append(
            LedgerEvent(
                ply=ply,
                kind=LedgerEventKind.PAYMENT,
                debt_id=target.debt_id,
                amount=pay,
            )
        )
        if pay >= due - EPS:
            # 全額返済なら終端の CLOSED にする
            entries[i] = _replace_entry(
                target, outstanding=0.0, balance_ply=ply, status=DebtStatus.CLOSED
            )
            events.append(
                LedgerEvent(
                    ply=ply,
                    kind=LedgerEventKind.FULLY_REPAID,
                    debt_id=target.debt_id,
                    amount=pay,
                )
            )
        else:
            # 一部返済なら残高を確定し直す（利息はこの手数から数え直す）
            entries[i] = _replace_entry(target, outstanding=due - pay, balance_ply=ply)

    paid = float(amount) - remaining
    new_ledger = DebtLedger(
        entries=tuple(entries), events=tuple(events), next_number=ledger.next_number
    )
    return new_ledger, paid


# 満期を過ぎた借金を延滞にし、猶予を超えたものを不履行にする。
# {
#   "責務": {"advance_maturity": "満期の経過に応じて借金を延滞・不履行へ進める"},
#   "処理": [
#     "残高がある OPEN または DELINQUENT で満期を過ぎたものを選ぶ",
#     "満期超過で DELINQUENT、猶予超過で DEFAULT にする",
#     "状態が変わった時だけイベントを記録する"
#   ],
#   "引数": {"ledger": "台帳（変えない）", "ply": "判定する手数", "policy": "方針（猶予の手数）"},
#   "戻り値": {"ledger": "更新後の新しい台帳"},
#   "補足": ["OPEN から猶予超過の時は DELINQUENT と DEFAULT の両方を記録する"]
# }
def advance_maturity(
    ledger: DebtLedger, ply: int, policy: EggraBankPolicy
) -> DebtLedger:
    entries = list(ledger.entries)
    events = list(ledger.events)
    for i, entry in enumerate(entries):
        if (
            entry.status not in (DebtStatus.OPEN, DebtStatus.DELINQUENT)
            or entry.outstanding <= EPS
        ):
            continue
        # 満期前の借金は変えない
        if ply <= entry.maturity_ply:
            continue
        status = entry.status
        if status is DebtStatus.OPEN:
            # 満期を初めて過ぎた時は延滞にする
            status = DebtStatus.DELINQUENT
            events.append(
                LedgerEvent(
                    ply=ply,
                    kind=LedgerEventKind.DELINQUENT,
                    debt_id=entry.debt_id,
                    amount=entry.outstanding,
                )
            )
        if ply > entry.maturity_ply + policy.default_grace_ply:
            # 猶予を超えた延滞は不履行にする
            status = DebtStatus.DEFAULT
            events.append(
                LedgerEvent(
                    ply=ply,
                    kind=LedgerEventKind.DEFAULT,
                    debt_id=entry.debt_id,
                    amount=entry.outstanding,
                )
            )
        entries[i] = _replace_entry(entry, status=status)
    return DebtLedger(
        entries=tuple(entries), events=tuple(events), next_number=ledger.next_number
    )


# 返済計画が崩れた借金を、呼び出し側の判断で不履行にする。
# {
#   "責務": {"declare_default": "指定した借金を不履行にする"},
#   "引数": {"ledger": "台帳（変えない）", "debt_id": "借金の識別子", "ply": "不履行にする手数"},
#   "戻り値": {"ledger": "更新後の新しい台帳"},
#   "エラー": {"KeyError": "識別子の借金が無い", "ValueError": "CLOSED の借金を不履行にしようとした"},
#   "補足": ["既に DEFAULT なら台帳をそのまま返す"]
# }
def declare_default(ledger: DebtLedger, debt_id: str, ply: int) -> DebtLedger:
    entries = list(ledger.entries)
    events = list(ledger.events)
    for i, entry in enumerate(entries):
        if entry.debt_id != debt_id:
            continue
        # 完済済みの借金は不履行にできない
        if entry.status is DebtStatus.CLOSED:
            raise ValueError("CLOSED の借金は不履行にできません")
        if entry.status is DebtStatus.DEFAULT:
            return ledger
        entries[i] = _replace_entry(entry, status=DebtStatus.DEFAULT)
        events.append(
            LedgerEvent(
                ply=ply,
                kind=LedgerEventKind.DEFAULT,
                debt_id=debt_id,
                amount=entry.outstanding,
            )
        )
        return DebtLedger(
            entries=tuple(entries), events=tuple(events), next_number=ledger.next_number
        )
    raise KeyError(debt_id)


# 未返済残高と不履行残高に応じた減点を求める。
# {
#   "責務": {"outstanding_penalty": "台帳の残高に応じた評価の減点を求める"},
#   "処理": ["OPEN と DELINQUENT の残高に existing_debt_weight を掛ける", "DEFAULT の残高に default_penalty_weight を掛ける", "両方を足す"],
#   "引数": {"ledger": "台帳", "policy": "方針"},
#   "戻り値": {"penalty": "減点（0 以上）"}
# }
def outstanding_penalty(ledger: DebtLedger, policy: EggraBankPolicy) -> float:
    penalty = 0.0
    for entry in ledger.entries:
        if entry.status in (DebtStatus.OPEN, DebtStatus.DELINQUENT):
            penalty += entry.outstanding * policy.existing_debt_weight
        elif entry.status is DebtStatus.DEFAULT:
            penalty += entry.outstanding * policy.default_penalty_weight
    return penalty


# 基準評価に融資の補正と減点を加えて、評価値を求める。
# {
#   "責務": {"bank_score": "基準評価に有界な融資補正と減点を加えた評価値を求める"},
#   "処理": [
#     "承認時だけ融資の採算を 0 から補正上限の範囲に収めて補正にする",
#     "台帳の残高に応じた減点を求める",
#     "基準評価に補正を足し、減点と新規の危険度の減点を引く"
#   ],
#   "引数": {
#     "base_value": "基準の評価値（返済見込みを含まない）",
#     "decision": "融資判定の結果（LoanDecision）",
#     "ledger": "判定時点の台帳",
#     "policy": "方針"
#   },
#   "戻り値": {"score": "銀行の評価値"},
#   "補足": ["返済見込みは補正 1 回だけに使い、基準評価と二重計上しない"]
# }
def bank_score(
    base_value: float,
    decision: LoanDecision,
    ledger: DebtLedger,
    policy: EggraBankPolicy,
) -> float:
    # 承認された融資の採算だけを、上限つきの補正にする
    bonus = 0.0
    if decision.approved:
        bonus = min(max(decision.loan_value, 0.0), policy.loan_bonus_cap)
    penalty = outstanding_penalty(ledger, policy)
    return (
        base_value + bonus - penalty - decision.default_risk * policy.new_default_weight
    )


# 借金の一部の値を差し替えた新しい借金を返す（内部用）。
# {
#   "責務": {"_replace_entry": "借金の指定した項目だけを差し替えた新しい値を作る"},
#   "引数": {"entry": "元の借金", "changes": "差し替える項目（キーワード引数）"},
#   "戻り値": {"entry": "差し替え後の借金"}
# }
def _replace_entry(entry: DebtEntry, **changes: object) -> DebtEntry:
    # 不変の値なので、差し替えは dataclasses の複製で行う
    return replace(entry, **changes)
