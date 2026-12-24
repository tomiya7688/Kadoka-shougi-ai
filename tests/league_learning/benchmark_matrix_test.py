"""benchmark_matrix.py の固定条件・matrix・最悪相手層の勝率を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from fractions import Fraction
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import benchmark_matrix  # noqa: E402
from population_gate import PopulationGateError  # noqa: E402

CONDITION = {"node_budget": "1000", "seed": "17", "version": "sabaku_stage2_v1"}


def entry(candidate, population, games, a_win, condition=None):
    return {
        "candidate": candidate,
        "population": population,
        "games": games,
        "a_win": a_win,
        "condition": dict(CONDITION if condition is None else condition),
    }


class BuildBenchmarkTest(unittest.TestCase):
    def test_matrix_rates_and_condition_are_kept(self):
        result = benchmark_matrix.build_benchmark(
            10,
            [entry("cand", "self_play", 20, 15), entry("cand", "old_generation", 10, 4)],
        )
        self.assertEqual(result["condition"], CONDITION)
        self.assertEqual(result["min_games"], 10)
        self.assertEqual(result["matrix"]["cand"]["self_play"]["rate"], Fraction(3, 4))
        self.assertEqual(result["matrix"]["cand"]["old_generation"]["rate"], Fraction(2, 5))
        self.assertEqual(list(result["matrix"]["cand"]), ["old_generation", "self_play"])

    def test_worst_population_uses_only_populations_with_enough_games(self):
        result = benchmark_matrix.build_benchmark(
            10,
            [
                entry("cand", "self_play", 20, 15),
                entry("cand", "old_generation", 10, 4),
                # 局数が min_games 未満の相手層は最悪の判定に使わない。
                entry("cand", "random", 3, 0),
            ],
        )
        robust = result["robustness"]["cand"]
        self.assertEqual(robust["worst_population"], "old_generation")
        self.assertEqual(robust["worst_rate"], Fraction(2, 5))
        self.assertEqual(robust["undetermined"], ["random"])
        self.assertEqual(robust["missing"], [])

    def test_no_determined_population_gives_none(self):
        result = benchmark_matrix.build_benchmark(50, [entry("cand", "self_play", 20, 15)])
        robust = result["robustness"]["cand"]
        self.assertIsNone(robust["worst_population"])
        self.assertIsNone(robust["worst_rate"])
        self.assertEqual(robust["undetermined"], ["self_play"])

    def test_missing_population_is_listed_per_candidate(self):
        result = benchmark_matrix.build_benchmark(
            10,
            [entry("a", "self_play", 20, 10), entry("a", "random", 20, 10), entry("b", "self_play", 20, 10)],
        )
        self.assertEqual(result["robustness"]["a"]["missing"], [])
        self.assertEqual(result["robustness"]["b"]["missing"], ["random"])

    def test_ties_and_input_order_do_not_change_result(self):
        forward = benchmark_matrix.build_benchmark(
            10,
            [entry("c", "b_pop", 20, 10), entry("c", "a_pop", 20, 10)],
        )
        backward = benchmark_matrix.build_benchmark(
            10,
            [entry("c", "a_pop", 20, 10), entry("c", "b_pop", 20, 10)],
        )
        self.assertEqual(forward, backward)
        self.assertEqual(forward["robustness"]["c"]["worst_population"], "a_pop")

    def test_different_condition_is_rejected(self):
        other = dict(CONDITION, node_budget="2000")
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(
                10,
                [entry("cand", "self_play", 20, 10), entry("cand", "random", 20, 10, other)],
            )

    def test_duplicate_candidate_population_pair_is_rejected(self):
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(
                10,
                [entry("cand", "self_play", 20, 10), entry("cand", "self_play", 20, 12)],
            )

    def test_invalid_inputs_are_rejected(self):
        ok = entry("cand", "self_play", 20, 10)
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(0, [ok])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(True, [ok])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, [])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, ["not a dict"])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, [entry("", "self_play", 20, 10)])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, [entry("cand", "self_play", 20, 21)])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, [entry("cand", "self_play", 0, 0)])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, [entry("cand", "self_play", 20, 10, {})])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, [entry("cand", "self_play", 20, 10, {"seed": 17})])
        with self.assertRaises(PopulationGateError):
            benchmark_matrix.build_benchmark(10, [{"candidate": "cand"}])


if __name__ == "__main__":
    unittest.main()
