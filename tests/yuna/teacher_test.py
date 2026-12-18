"""教師（専門家・委員会・計算予算・RichTarget）の検査（Issue #316）。"""

from __future__ import annotations

import unittest

import numpy as np

from support import FixedExpert  # noqa: E402
from privileged_distill.teacher import BudgetExceeded, ComputeLedger, ExpertOutput, RichTarget, TeacherCommittee, distill_weight, pairwise_disagreement, soften


class TeacherTest(unittest.TestCase):
    # {
    #   "責務": {"test_expert_output_range": "専門家の出力の値域を検査することを確かめる"},
    #   "処理": ["和が 1 でない方策と、範囲外の価値を拒否する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_expert_output_range(self):
        with self.assertRaises(ValueError):
            ExpertOutput("e", np.array([0.2, 0.2]), 0.0, 1.0)
        with self.assertRaises(ValueError):
            ExpertOutput("e", np.array([0.5, 0.5]), 1.5, 1.0)
        with self.assertRaises(ValueError):
            ExpertOutput("e", np.array([0.5, 0.5]), 0.0, -1.0)

    # {
    #   "責務": {"test_ledger_blocks_overspend": "計算予算の超過を拒否することを確かめる"},
    #   "処理": ["上限を超える消費を要求する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_ledger_blocks_overspend(self):
        ledger = ComputeLedger(5.0)
        ledger.consume("a", 3.0)
        with self.assertRaises(BudgetExceeded):
            ledger.consume("b", 3.0)
        self.assertEqual(ledger.by_expert, {"a": 3.0})

    # {
    #   "責務": {"test_committee_skips_over_budget": "予算を超える専門家を除外して記録することを確かめる"},
    #   "処理": ["コストの大きい専門家と小さい専門家を組み、予算を超えるものが skipped に入ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_committee_skips_over_budget(self):
        cheap = FixedExpert("cheap", [0.9, 0.1], 0.5, cost=1.0)
        big = FixedExpert("big", [0.1, 0.9], -0.5, cost=50.0)
        committee = TeacherCommittee([big, cheap], units=10.0)
        target = committee.evaluate(None)
        self.assertEqual(committee.skipped, ["big"])
        self.assertEqual(target.expert_names, ("cheap",))
        self.assertAlmostEqual(target.compute_units, 1.0)

    # {
    #   "責務": {"test_committee_weights_and_disagreement": "重み付き統合と不一致の計算を確かめる"},
    #   "処理": ["同じ方策の 2 人は不一致 0、逆の方策は不一致 1 になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_committee_weights_and_disagreement(self):
        same = TeacherCommittee([FixedExpert("a", [0.7, 0.3], 0.2), FixedExpert("b", [0.7, 0.3], 0.2)], units=10.0).evaluate(None)
        self.assertAlmostEqual(same.teacher_disagreement, 0.0)
        self.assertAlmostEqual(same.value, 0.2)
        opposite = pairwise_disagreement([np.array([1.0, 0.0]), np.array([0.0, 1.0])])
        self.assertAlmostEqual(opposite, 1.0)
        self.assertAlmostEqual(sum(same.wdl), 1.0)
        self.assertTrue(np.all(same.regret >= 0))

    # {
    #   "責務": {"test_soften_and_weight": "温度と学習重みの規則を確かめる"},
    #   "処理": ["温度が高いほど平らになり、重みは下限を下回らないことを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_soften_and_weight(self):
        p = np.array([0.8, 0.2])
        self.assertGreater(soften(p, 2.0)[1], soften(p, 1.0)[1])
        with self.assertRaises(ValueError):
            soften(p, 0.0)
        t = RichTarget(p, 0.0, (0.5, 0.0, 0.5), np.zeros(2), 0.0, 1.0, 0.0, 0, ("a",), 1.0)
        self.assertAlmostEqual(distill_weight(t, floor=0.1), 0.1)

    # {
    #   "責務": {"test_rich_target_record_round_trip": "RichTarget を辞書へ書いて戻しても同じことを確かめる"},
    #   "処理": ["to_record と from_record を通す"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_rich_target_record_round_trip(self):
        target = TeacherCommittee([FixedExpert("a", [0.6, 0.4], 0.3)], units=5.0).evaluate(None)
        back = RichTarget.from_record(target.to_record())
        np.testing.assert_allclose(back.soft_policy, target.soft_policy)
        self.assertEqual(back.best_move, target.best_move)


if __name__ == "__main__":
    unittest.main()
