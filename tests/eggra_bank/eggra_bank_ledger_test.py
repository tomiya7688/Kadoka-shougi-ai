"""エッグラ銀行の借金台帳・融資判定・返済配分の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "eggra_bank"))

import eggra_bank_ledger as eb


# {
#   "責務": {"EggraBankLedgerTest": "借金台帳・融資判定・返済配分・評価補正の値と状態遷移を確かめる"},
#   "処理": ["入力の検査を確かめる", "利息と必要返済額を確かめる", "融資判定の理由を確かめる", "preview が台帳を変えないことを確かめる", "返済配分と状態遷移を確かめる", "評価補正の上限を確かめる"],
#   "補足": ["期待値は手計算で書く", "数値は EggraBankPolicy の仮の値（#389）に基づく"]
# }
class EggraBankLedgerTest(unittest.TestCase):
    # {
    #   "責務": {"_plan": "返済計画を 1 つ作る"},
    #   "引数": {"expected": "返済見込み額", "confidence": "確からしさ"},
    #   "戻り値": {"plan": "返済計画（RepaymentPlan）"}
    # }
    @staticmethod
    def _plan(expected: float, confidence: float) -> eb.RepaymentPlan:
        return eb.RepaymentPlan(
            source=eb.RepaymentSource.MATERIAL_RECOVERY,
            expected_repayment=expected,
            expected_maturity_ply=20,
            confidence=confidence,
        )

    # {
    #   "責務": {"_entry": "借金を 1 件作る（残高の既定は元本、確定手数の既定は発行手数）"},
    #   "引数": {
    #     "debt_id": "識別子", "debt_type": "種類", "principal": "元本", "rate": "利率",
    #     "issued": "発行手数", "maturity": "満期", "outstanding": "残高（省略時は元本）",
    #     "balance": "残高の確定手数（省略時は発行手数）", "status": "状態"
    #   },
    #   "戻り値": {"entry": "借金（DebtEntry）"}
    # }
    @classmethod
    def _entry(
        cls,
        debt_id: str,
        debt_type: eb.DebtType,
        principal: float,
        rate: float,
        issued: int,
        maturity: int,
        outstanding: float | None = None,
        balance: int | None = None,
        status: eb.DebtStatus = eb.DebtStatus.OPEN,
    ) -> eb.DebtEntry:
        return eb.DebtEntry(
            debt_id=debt_id,
            debt_type=debt_type,
            principal=principal,
            interest_rate=rate,
            issued_ply=issued,
            maturity_ply=maturity,
            balance_ply=issued if balance is None else balance,
            outstanding=principal if outstanding is None else outstanding,
            status=status,
            plan=cls._plan(5.0, 0.5),
        )

    # {
    #   "責務": {"_candidate": "角損などの融資候補を 1 件作る（満期 20、既定の危険度 0.1、安定度 1.0）"},
    #   "引数": {"principal": "元本", "expected": "返済見込み額", "confidence": "確からしさ", "default_risk": "危険度"},
    #   "戻り値": {"candidate": "融資候補（LoanCandidate）"}
    # }
    @classmethod
    def _candidate(
        cls,
        principal: float = 4.0,
        expected: float = 9.0,
        confidence: float = 0.9,
        default_risk: float = 0.1,
    ) -> eb.LoanCandidate:
        return eb.LoanCandidate(
            debt_type=eb.DebtType.MATERIAL,
            principal=principal,
            maturity_ply=20,
            plan=cls._plan(expected, confidence),
            default_risk=default_risk,
            stability=1.0,
        )

    # 入力の範囲外を拒否する
    def test_invalid_inputs_are_rejected(self) -> None:
        # 確からしさが 1 を超える返済計画は作れない
        with self.assertRaises(ValueError):
            self._plan(5.0, 1.5)
        # 満期が発行手数以下の借金は作れない
        with self.assertRaises(ValueError):
            self._entry("D1", eb.DebtType.MATERIAL, 4.0, 0.08, issued=10, maturity=10)
        # 元本が 0 の借金は作れない（融資候補では INVALID_PRINCIPAL で却下する）
        with self.assertRaises(ValueError):
            self._entry("D1", eb.DebtType.MATERIAL, 0.0, 0.08, issued=10, maturity=20)
        # 負の元本の候補は作れない
        with self.assertRaises(ValueError):
            self._candidate(principal=-1.0)
        # 安定度が範囲外の候補は作れない
        with self.assertRaises(ValueError):
            eb.LoanCandidate(
                eb.DebtType.MATERIAL, 4.0, 20, self._plan(9.0, 0.9), 0.1, 2.0
            )
        # 返済額が負の配分は拒否する
        with self.assertRaises(ValueError):
            eb.apply_repayment(eb.DebtLedger(), 12, -1.0)

    # 利息は残高を確定した手数からの単利で増える
    def test_required_repayment_accrues_simple_interest(self) -> None:
        entry = self._entry(
            "D1", eb.DebtType.MATERIAL, 8.0, 0.08, issued=10, maturity=30
        )
        # 2 手経過で 8 * (1 + 0.08 * 2) = 9.28
        self.assertAlmostEqual(eb.required_repayment(entry, 12), 9.28)
        # 確定より前の手数は拒否する
        with self.assertRaises(ValueError):
            eb.required_repayment(entry, 9)

    # 満期時点の必要返済額・信用度・融資の採算を求め、条件を通れば承認する
    def test_preview_approves_and_reports_numbers(self) -> None:
        decision = eb.preview_loan(
            eb.DebtLedger(),
            self._candidate(),
            eb.EggraBankPolicy(),
            ply=10,
            base_value=5.0,
        )
        # 満期時点の必要返済額は 4 * (1 + 0.08 * 10) = 7.2
        self.assertAlmostEqual(decision.required_at_maturity, 7.2)
        # 信用度は 0.9 * 9 / 7.2 = 1.125
        self.assertAlmostEqual(decision.credit_score, 1.125)
        # 融資の採算は 9 - 7.2 - 0.1 * 4 * 1 = 1.4
        self.assertAlmostEqual(decision.loan_value, 1.4)
        # 与信上限は min(20, 10 * 1.0) = 10
        self.assertAlmostEqual(decision.credit_limit, 10.0)
        self.assertTrue(decision.approved)
        self.assertIs(decision.reason, eb.LoanReason.APPROVED)

    # 判定の理由を、判定の順に確かめる
    def test_preview_reasons_follow_order(self) -> None:
        policy = eb.EggraBankPolicy()
        empty = eb.DebtLedger()

        # 元本が 0 は INVALID_PRINCIPAL
        decision = eb.preview_loan(
            empty, self._candidate(principal=0.0), policy, 10, 5.0
        )
        self.assertIs(decision.reason, eb.LoanReason.INVALID_PRINCIPAL)

        # 返済見込みが小さいと信用度が足りず LOW_CREDIT（0.9 * 1 / 7.2 = 0.125 < 1.0）
        decision = eb.preview_loan(
            empty, self._candidate(expected=1.0), policy, 10, 5.0
        )
        self.assertIs(decision.reason, eb.LoanReason.LOW_CREDIT)

        # 危険度が 0.3 を超えると HIGH_DEFAULT_RISK（信用度は足りている）
        decision = eb.preview_loan(
            empty, self._candidate(default_risk=0.5), policy, 10, 5.0
        )
        self.assertIs(decision.reason, eb.LoanReason.HIGH_DEFAULT_RISK)

        # 基準評価が 0 以下だと与信上限が 0 になり CREDIT_LIMIT
        decision = eb.preview_loan(empty, self._candidate(), policy, 10, 0.0)
        self.assertAlmostEqual(decision.credit_limit, 0.0)
        self.assertIs(decision.reason, eb.LoanReason.CREDIT_LIMIT)

        # 未返済の件数が上限に達すると OPEN_LIMIT
        one_open = eb.DebtLedger(
            entries=(self._entry("D1", eb.DebtType.MATERIAL, 1.0, 0.08, 1, 30),),
            next_number=2,
        )
        tight = eb.EggraBankPolicy(max_open_debts=1)
        decision = eb.preview_loan(one_open, self._candidate(), tight, 10, 5.0)
        self.assertIs(decision.reason, eb.LoanReason.OPEN_LIMIT)

    # preview は台帳を変えず、issue は承認時だけ台帳に借金を 1 件加える
    def test_preview_does_not_mutate_and_issue_records_entry(self) -> None:
        policy = eb.EggraBankPolicy()
        ledger = eb.DebtLedger()
        before = (ledger.entries, ledger.events, ledger.next_number)

        eb.preview_loan(ledger, self._candidate(), policy, 10, 5.0)
        self.assertEqual((ledger.entries, ledger.events, ledger.next_number), before)

        decision, issued = eb.issue_loan(ledger, self._candidate(), policy, 10, 5.0)
        self.assertTrue(decision.approved)
        # 元の台帳は変わらない
        self.assertEqual((ledger.entries, ledger.events, ledger.next_number), before)
        # 発行後は D1 が 1 件、残高は元本、状態は OPEN
        self.assertEqual(len(issued.entries), 1)
        entry = issued.entries[0]
        self.assertEqual(entry.debt_id, "D1")
        self.assertAlmostEqual(entry.outstanding, 4.0)
        self.assertIs(entry.status, eb.DebtStatus.OPEN)
        self.assertEqual(issued.events[-1].kind, eb.LedgerEventKind.LOAN_ISSUED)
        self.assertEqual(issued.next_number, 2)

        # 却下なら台帳をそのまま返す
        rejected, same = eb.issue_loan(
            ledger, self._candidate(expected=1.0), policy, 10, 5.0
        )
        self.assertFalse(rejected.approved)
        self.assertIs(same, ledger)

    # 返済は利率の高い借金から順に配分し、合計は返済額を超えない
    def test_repayment_allocates_by_rate_deterministically(self) -> None:
        # D1: 元本 8、利率 0.08、発行 10 で残高確定 10。D2: 元本 2、利率 0.25、発行 12
        ledger = eb.DebtLedger(
            entries=(
                self._entry(
                    "D1", eb.DebtType.MATERIAL, 8.0, 0.08, issued=10, maturity=30
                ),
                self._entry(
                    "D2", eb.DebtType.KING_SAFETY, 2.0, 0.25, issued=12, maturity=30
                ),
            ),
            next_number=3,
        )
        # 手数 14 の必要返済額: D2 は 2 * (1 + 0.25 * 2) = 3.0、D1 は 8 * (1 + 0.08 * 4) = 10.56
        after, paid = eb.apply_repayment(ledger, 14, 5.0)
        # 利率の高い D2 が先に 3.0 で完済、残り 2.0 を D1 へ
        self.assertAlmostEqual(paid, 5.0)
        by_id = {entry.debt_id: entry for entry in after.entries}
        self.assertIs(by_id["D2"].status, eb.DebtStatus.CLOSED)
        self.assertAlmostEqual(by_id["D2"].outstanding, 0.0)
        self.assertAlmostEqual(by_id["D1"].outstanding, 10.56 - 2.0)
        self.assertEqual(by_id["D1"].balance_ply, 14)
        kinds = [event.kind for event in after.events]
        self.assertEqual(
            kinds,
            [
                eb.LedgerEventKind.PAYMENT,
                eb.LedgerEventKind.FULLY_REPAID,
                eb.LedgerEventKind.PAYMENT,
            ],
        )
        # 元の台帳は変わらない
        self.assertAlmostEqual(ledger.entries[0].outstanding, 8.0)

        # 返済額が残高より多くても、配分は必要返済額の合計を超えない
        everything, paid_all = eb.apply_repayment(ledger, 14, 100.0)
        self.assertAlmostEqual(paid_all, 3.0 + 10.56)
        self.assertTrue(
            all(entry.status is eb.DebtStatus.CLOSED for entry in everything.entries)
        )

        # 同じ入力は同じ結果になる（決定性）
        again, paid_again = eb.apply_repayment(ledger, 14, 5.0)
        self.assertEqual(again, after)
        self.assertEqual(paid_again, paid)

    # 満期を過ぎると延滞になり、猶予を過ぎると不履行になる
    def test_maturity_moves_to_delinquent_then_default(self) -> None:
        policy = eb.EggraBankPolicy(default_grace_ply=4)
        ledger = eb.DebtLedger(
            entries=(self._entry("D1", eb.DebtType.MATERIAL, 4.0, 0.08, 10, 20),),
            next_number=2,
        )

        # 満期ちょうどではまだ延滞にしない
        same = eb.advance_maturity(ledger, 20, policy)
        self.assertIs(same.entries[0].status, eb.DebtStatus.OPEN)

        # 満期後 21 手目で延滞になり、イベントが 1 件増える
        late = eb.advance_maturity(ledger, 21, policy)
        self.assertIs(late.entries[0].status, eb.DebtStatus.DELINQUENT)
        self.assertEqual(late.events[-1].kind, eb.LedgerEventKind.DELINQUENT)

        # 猶予（4 手）を超えた 25 手目で不履行になる（OPEN からなら延滞と不履行の両方を記録する）
        defaulted = eb.advance_maturity(ledger, 25, policy)
        self.assertIs(defaulted.entries[0].status, eb.DebtStatus.DEFAULT)
        kinds = [event.kind for event in defaulted.events]
        self.assertEqual(
            kinds[-2:], [eb.LedgerEventKind.DELINQUENT, eb.LedgerEventKind.DEFAULT]
        )

        # 完済済みの借金は満期を過ぎても変わらない
        closed = eb.DebtLedger(
            entries=(
                self._entry(
                    "D1",
                    eb.DebtType.MATERIAL,
                    4.0,
                    0.08,
                    10,
                    20,
                    outstanding=0.0,
                    status=eb.DebtStatus.CLOSED,
                ),
            ),
            next_number=2,
        )
        self.assertIs(
            eb.advance_maturity(closed, 30, policy).entries[0].status,
            eb.DebtStatus.CLOSED,
        )

    # declare_default は残高のある借金だけを不履行にし、完済や不明な識別子は拒否する
    def test_declare_default_rules(self) -> None:
        open_entry = self._entry("D1", eb.DebtType.MATERIAL, 4.0, 0.08, 10, 30)
        closed_entry = self._entry(
            "D2",
            eb.DebtType.SPACE,
            2.0,
            0.05,
            10,
            30,
            outstanding=0.0,
            status=eb.DebtStatus.CLOSED,
        )
        ledger = eb.DebtLedger(entries=(open_entry, closed_entry), next_number=3)

        defaulted = eb.declare_default(ledger, "D1", 15)
        self.assertIs(defaulted.entries[0].status, eb.DebtStatus.DEFAULT)
        self.assertEqual(defaulted.events[-1].kind, eb.LedgerEventKind.DEFAULT)

        # 既に不履行なら台帳をそのまま返す
        self.assertIs(eb.declare_default(defaulted, "D1", 16), defaulted)

        with self.assertRaises(ValueError):
            eb.declare_default(ledger, "D2", 15)
        with self.assertRaises(KeyError):
            eb.declare_default(ledger, "D9", 15)

    # 与信上限は基準評価と安定度から決まり、上限と下限に収まる
    def test_credit_limit_is_bounded(self) -> None:
        policy = eb.EggraBankPolicy()
        self.assertAlmostEqual(eb.credit_limit(policy, -1.0, 1.0), 0.0)
        self.assertAlmostEqual(eb.credit_limit(policy, 5.0, 0.5), 5.0)
        self.assertAlmostEqual(eb.credit_limit(policy, 5.0, 1.0), 10.0)
        # 基準額を上げても上限 20 で頭打ち
        big = eb.EggraBankPolicy(credit_base_limit=30.0)
        self.assertAlmostEqual(eb.credit_limit(big, 5.0, 1.0), 20.0)

    # 残高に応じた減点は、未返済と不履行で重みを分けて足し合わせる
    def test_outstanding_penalty_uses_weights(self) -> None:
        policy = eb.EggraBankPolicy(
            existing_debt_weight=0.5, default_penalty_weight=1.0
        )
        ledger = eb.DebtLedger(
            entries=(
                self._entry("D1", eb.DebtType.MATERIAL, 4.0, 0.08, 10, 30),
                self._entry(
                    "D2",
                    eb.DebtType.TEMPO,
                    3.0,
                    0.12,
                    10,
                    30,
                    status=eb.DebtStatus.DEFAULT,
                ),
            ),
            next_number=3,
        )
        # 未返済 4 * 0.5 = 2.0、不履行 3 * 1.0 = 3.0
        self.assertAlmostEqual(eb.outstanding_penalty(ledger, policy), 5.0)

    # 評価補正は承認時だけ、融資の採算を 0 から上限の範囲に収めて加える
    def test_bank_score_bonus_is_bounded(self) -> None:
        policy = eb.EggraBankPolicy()
        empty = eb.DebtLedger()
        # 承認・採算 1.4・危険度 0.1 なら 5 + 1.4 - 0.1 = 6.3
        approved = eb.preview_loan(empty, self._candidate(), policy, 10, 5.0)
        self.assertAlmostEqual(eb.bank_score(5.0, approved, empty, policy), 6.3)

        # 採算が上限 2.0 を超えても補正は 2.0 まで
        big = eb.LoanDecision(
            approved=True,
            reason=eb.LoanReason.APPROVED,
            principal=4.0,
            required_at_maturity=7.2,
            credit_score=1.2,
            loan_value=10.0,
            credit_limit=10.0,
            exposure=0.0,
            default_risk=0.0,
        )
        self.assertAlmostEqual(eb.bank_score(5.0, big, empty, policy), 7.0)

        # 却下なら補正は 0 で、危険度の減点だけが残る
        rejected = eb.preview_loan(
            empty, self._candidate(expected=1.0), policy, 10, 5.0
        )
        self.assertAlmostEqual(eb.bank_score(5.0, rejected, empty, policy), 5.0 - 0.1)


if __name__ == "__main__":
    unittest.main()
