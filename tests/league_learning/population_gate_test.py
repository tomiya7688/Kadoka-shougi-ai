"""population_gate.py の配分・勝率・退行判定を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from fractions import Fraction
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import population_gate  # noqa: E402
from population_gate import PopulationGateError  # noqa: E402


class AllocateQuotaTest(unittest.TestCase):
    def test_sum_equals_total_and_keeps_input_order(self):
        quota = population_gate.allocate_quota(10, {"self_play": 1, "old_generation": 1, "heterogeneous": 1})
        self.assertEqual(sum(quota.values()), 10)
        self.assertEqual(list(quota), ["self_play", "old_generation", "heterogeneous"])
        # 1:1:1 で 10 局は 3・3・3 に分け、残りの 1 局は剰余が同じなので名前順で先頭の heterogeneous に配る。
        self.assertEqual(quota, {"self_play": 3, "old_generation": 3, "heterogeneous": 4})

    def test_weights_ratio_and_largest_remainder(self):
        quota = population_gate.allocate_quota(100, {"a": 2, "b": 1, "c": 1})
        self.assertEqual(quota, {"a": 50, "b": 25, "c": 25})
        quota = population_gate.allocate_quota(5, {"x": 1, "y": 3})
        self.assertEqual(quota, {"x": 1, "y": 4})

    def test_zero_total_gives_all_zero(self):
        self.assertEqual(population_gate.allocate_quota(0, {"a": 1, "b": 2}), {"a": 0, "b": 0})

    def test_same_input_gives_same_output(self):
        weights = {"p": 3, "q": 3, "r": 3}
        first = population_gate.allocate_quota(7, weights)
        for _ in range(5):
            self.assertEqual(population_gate.allocate_quota(7, weights), first)

    def test_invalid_inputs_raise(self):
        with self.assertRaises(PopulationGateError):
            population_gate.allocate_quota(-1, {"a": 1})
        with self.assertRaises(PopulationGateError):
            population_gate.allocate_quota(True, {"a": 1})
        with self.assertRaises(PopulationGateError):
            population_gate.allocate_quota(10, {})
        with self.assertRaises(PopulationGateError):
            population_gate.allocate_quota(10, {"": 1})
        with self.assertRaises(PopulationGateError):
            population_gate.allocate_quota(10, {"a": 0})
        with self.assertRaises(PopulationGateError):
            population_gate.allocate_quota(10, {"a": True})


class PopulationRateTest(unittest.TestCase):
    def test_rate_is_exact_fraction(self):
        self.assertEqual(population_gate.population_rate({"games": 3, "a_win": 1}), Fraction(1, 3))

    def test_invalid_stats_raise(self):
        for stat in (
            {"games": 0, "a_win": 0},
            {"games": 10, "a_win": 11},
            {"games": 10, "a_win": -1},
            {"games": 10.0, "a_win": 5},
            {"games": 10},
            "not a dict",
        ):
            with self.subTest(stat=stat), self.assertRaises(PopulationGateError):
                population_gate.population_rate(stat)


def stats(pairs: dict[str, tuple[int, int]]) -> dict[str, dict]:
    return {name: {"games": games, "a_win": wins} for name, (wins, games) in pairs.items()}


class JudgePopulationGateTest(unittest.TestCase):
    def test_pass_when_no_population_regresses(self):
        before = stats({"self": (50, 200), "old": (100, 200)})
        after = stats({"self": (120, 200), "old": (100, 200)})
        result = population_gate.judge_population_gate(200, Fraction(1, 20), before, after)
        self.assertEqual(result["decision"], population_gate.DECISION_PASS)
        self.assertEqual(result["regressed"], [])
        self.assertEqual(result["undetermined"], [])
        # 低下が最も大きい相手層は、改善した self ではなく、変化の無い old（低下 0）になる。
        self.assertEqual(result["worst_population"], "old")
        self.assertEqual(result["worst_drop"], Fraction(0))

    def test_reject_when_drop_exceeds_max_drop(self):
        before = stats({"self": (100, 200), "old": (120, 200)})
        after = stats({"self": (120, 200), "old": (100, 200)})
        result = population_gate.judge_population_gate(200, Fraction(1, 20), before, after)
        self.assertEqual(result["decision"], population_gate.DECISION_REJECT)
        self.assertEqual(result["regressed"], ["old"])
        self.assertEqual(result["worst_population"], "old")
        self.assertEqual(result["worst_drop"], Fraction(1, 10))

    def test_drop_equal_to_max_drop_is_not_regression(self):
        before = stats({"old": (100, 200)})
        after = stats({"old": (90, 200)})
        result = population_gate.judge_population_gate(200, Fraction(1, 20), before, after)
        self.assertEqual(result["decision"], population_gate.DECISION_PASS)

    def test_min_games_boundary(self):
        before = stats({"old": (100, 200)})
        after = stats({"old": (100, 199)})
        result = population_gate.judge_population_gate(200, Fraction(1, 20), before, after)
        self.assertEqual(result["decision"], population_gate.DECISION_UNDETERMINED)
        self.assertEqual(result["undetermined"], ["old"])
        self.assertIsNone(result["worst_population"])
        after = stats({"old": (100, 200)})
        result = population_gate.judge_population_gate(200, Fraction(1, 20), before, after)
        self.assertEqual(result["decision"], population_gate.DECISION_PASS)

    def test_regression_takes_priority_over_undetermined(self):
        before = stats({"a": (150, 200), "b": (100, 200)})
        after = stats({"a": (50, 200), "b": (10, 50)})
        result = population_gate.judge_population_gate(200, Fraction(1, 20), before, after)
        self.assertEqual(result["decision"], population_gate.DECISION_REJECT)
        self.assertEqual(result["regressed"], ["a"])
        self.assertEqual(result["undetermined"], ["b"])

    def test_result_does_not_depend_on_key_order(self):
        before = stats({"a": (100, 200), "b": (100, 200)})
        after = stats({"a": (80, 200), "b": (80, 200)})
        first = population_gate.judge_population_gate(200, Fraction(0), before, after)
        reversed_before = dict(reversed(list(before.items())))
        reversed_after = dict(reversed(list(after.items())))
        second = population_gate.judge_population_gate(200, Fraction(0), reversed_before, reversed_after)
        self.assertEqual(first, second)
        self.assertEqual(first["worst_population"], "a")

    def test_invalid_inputs_raise(self):
        before = stats({"a": (100, 200)})
        with self.assertRaises(PopulationGateError):
            population_gate.judge_population_gate(0, Fraction(0), before, before)
        with self.assertRaises(PopulationGateError):
            population_gate.judge_population_gate(200, Fraction(-1), before, before)
        with self.assertRaises(PopulationGateError):
            population_gate.judge_population_gate(200, Fraction(3, 2), before, before)
        with self.assertRaises(PopulationGateError):
            population_gate.judge_population_gate(200, 0.05, before, before)
        with self.assertRaises(PopulationGateError):
            population_gate.judge_population_gate(200, Fraction(0), before, stats({"b": (1, 200)}))
        with self.assertRaises(PopulationGateError):
            population_gate.judge_population_gate(200, Fraction(0), {}, {})


if __name__ == "__main__":
    unittest.main()
