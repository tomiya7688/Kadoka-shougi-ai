"""sabaku_adoption.py の採用・戻し・判定保留と入力の拒否を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from fractions import Fraction
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import benchmark_matrix  # noqa: E402
import population_gate  # noqa: E402
import sabaku_adoption  # noqa: E402
from population_gate import PopulationGateError  # noqa: E402

CONDITION = {"node_budget": "1000", "seed": "17", "version": "sabaku_stage2_v1"}
MIN_GAMES = 10


# {
#   "責務": {"bench": "1 候補の対局集計から、固定条件付きの build_benchmark の結果を作るテスト用の補助"},
#   "引数": {"candidate": "候補名", "rows": "相手層名から (局数, 勝ち数) への辞書", "condition": "固定条件"},
#   "戻り値": {"bench": "build_benchmark の戻り値"}
# }
def bench(candidate, rows, condition=None):
    entries = [
        {"candidate": candidate, "population": name, "games": games, "a_win": a_win, "condition": condition or CONDITION}
        for name, (games, a_win) in rows.items()
    ]
    return benchmark_matrix.build_benchmark(MIN_GAMES, entries)


def gate(decision, regressed=None, undetermined=None):
    return {
        "decision": decision,
        "worst_population": None,
        "worst_drop": None,
        "regressed": regressed or [],
        "undetermined": undetermined or [],
        "min_games": MIN_GAMES,
        "max_drop": Fraction(1, 10),
    }


PASS = population_gate.DECISION_PASS


class JudgeSabakuAdoptionTest(unittest.TestCase):
    def test_adopt_when_worst_population_improves_enough_and_gate_passes(self):
        before = bench("base", {"self_play": (10, 6), "old_generation": (10, 4)})
        after = bench("trial", {"self_play": (10, 7), "old_generation": (10, 6)})
        result = sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS))
        self.assertEqual(result["decision"], "adopt")
        self.assertEqual(result["worst_gain"], Fraction(2, 10))
        self.assertEqual(result["before_worst"], {"population": "old_generation", "rate": Fraction(4, 10)})
        self.assertEqual(result["after_worst"], {"population": "old_generation", "rate": Fraction(6, 10)})

    def test_reject_when_gate_regresses_even_if_worst_improves(self):
        before = bench("base", {"self_play": (10, 6), "old_generation": (10, 4)})
        after = bench("trial", {"self_play": (10, 9), "old_generation": (10, 6)})
        result = sabaku_adoption.judge_sabaku_adoption(
            Fraction(1, 10), before, after, gate("reject", regressed=["self_play"])
        )
        self.assertEqual(result["decision"], "reject")
        self.assertIn("reject", result["reasons"][0])

    def test_reject_when_worst_gain_is_below_min_gain(self):
        before = bench("base", {"self_play": (10, 6), "old_generation": (10, 4)})
        after = bench("trial", {"self_play": (10, 7), "old_generation": (20, 9)})
        # 最悪相手層の勝率は 0.4 → 0.45 で、改善 0.05 は min_gain 0.1 に届かない。
        result = sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS))
        self.assertEqual(result["decision"], "reject")
        self.assertEqual(result["worst_gain"], Fraction(1, 20))

    def test_mean_win_rate_gain_alone_does_not_adopt(self):
        # 平均勝率は上がるが、最悪相手層（old_generation）の勝率は変わらない。
        before = bench("base", {"self_play": (10, 5), "old_generation": (10, 5)})
        after = bench("trial", {"self_play": (10, 10), "old_generation": (10, 5)})
        result = sabaku_adoption.judge_sabaku_adoption(Fraction(1, 100), before, after, gate(PASS))
        self.assertEqual(result["decision"], "reject")
        self.assertEqual(result["worst_gain"], Fraction(0))

    def test_undetermined_when_a_population_has_too_few_games(self):
        before = bench("base", {"self_play": (10, 6), "old_generation": (10, 4)})
        after = bench("trial", {"self_play": (10, 9), "old_generation": (3, 2)})
        result = sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS))
        self.assertEqual(result["decision"], "undetermined")
        self.assertTrue(any("old_generation" in reason for reason in result["reasons"]))

    def test_undetermined_when_gate_is_undetermined(self):
        before = bench("base", {"self_play": (10, 6), "old_generation": (10, 4)})
        after = bench("trial", {"self_play": (10, 7), "old_generation": (10, 6)})
        result = sabaku_adoption.judge_sabaku_adoption(
            Fraction(1, 10), before, after, gate("undetermined", undetermined=["old_generation"])
        )
        self.assertEqual(result["decision"], "undetermined")

    def test_undetermined_when_population_sets_differ(self):
        before = bench("base", {"self_play": (10, 6), "old_generation": (10, 4)})
        after = bench("trial", {"self_play": (10, 7), "heterogeneous": (10, 6)})
        result = sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS))
        self.assertEqual(result["decision"], "undetermined")

    def test_rejects_different_fixed_condition(self):
        before = bench("base", {"self_play": (10, 6)})
        after = bench("trial", {"self_play": (10, 7)}, condition={"node_budget": "2000", "seed": "17", "version": "sabaku_stage2_v1"})
        with self.assertRaises(PopulationGateError):
            sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS))

    def test_rejects_multiple_candidates_in_one_benchmark(self):
        before = benchmark_matrix.build_benchmark(
            MIN_GAMES,
            [
                {"candidate": "a", "population": "self_play", "games": 10, "a_win": 6, "condition": CONDITION},
                {"candidate": "b", "population": "self_play", "games": 10, "a_win": 6, "condition": CONDITION},
            ],
        )
        after = bench("trial", {"self_play": (10, 7)})
        with self.assertRaises(PopulationGateError):
            sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS))

    def test_rejects_invalid_min_gain_and_gate(self):
        before = bench("base", {"self_play": (10, 6)})
        after = bench("trial", {"self_play": (10, 7)})
        with self.assertRaises(PopulationGateError):
            sabaku_adoption.judge_sabaku_adoption(Fraction(3, 2), before, after, gate(PASS))
        with self.assertRaises(PopulationGateError):
            sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, {"decision": "unknown"})

    def test_same_input_gives_same_output(self):
        before = bench("base", {"self_play": (10, 6), "old_generation": (10, 4)})
        after = bench("trial", {"self_play": (10, 7), "old_generation": (10, 6)})
        first = sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS))
        for _ in range(3):
            self.assertEqual(sabaku_adoption.judge_sabaku_adoption(Fraction(1, 10), before, after, gate(PASS)), first)


if __name__ == "__main__":
    unittest.main()
