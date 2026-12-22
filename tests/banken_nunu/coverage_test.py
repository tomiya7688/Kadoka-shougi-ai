"""番犬ヌーヌーの coverage の集計と信頼度の調整（分割 6）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bnt  # noqa: E402
import coverage as cv  # noqa: E402


class CountTest(unittest.TestCase):
    def test_same_game_counts_once(self) -> None:
        counts = cv.count_visits([["a", "b", "a"], ["a", "c"]])
        self.assertEqual(counts, {"a": 2, "b": 1, "c": 1})

    def test_empty_position_id_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            cv.count_visits([["a", ""]])

    def test_summary_counts_covered_positions(self) -> None:
        policy = bnt.FamiliarityPolicy(min_coverage=2)
        summary = cv.coverage_summary({"a": 2, "b": 1, "c": 5}, policy)
        self.assertEqual(summary, {"positions": 3, "covered": 2, "ratio": 0.666667})
        self.assertEqual(cv.coverage_summary({}, policy), {"positions": 0, "covered": 0, "ratio": 0.0})


class ObservationTest(unittest.TestCase):
    def test_observation_uses_visits(self) -> None:
        obs = cv.make_observation("x", ["7g7f"], 1, {"x": 4})
        self.assertEqual(obs.coverage_visits, 4)
        self.assertEqual(cv.make_observation("y", [], 0, {}).coverage_visits, 0)

    def test_invalid_inputs_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            cv.make_observation("x", [], -1, {})
        with self.assertRaises(ValueError):
            cv.make_observation("x", [""], 0, {})


class TuneTest(unittest.TestCase):
    def test_threshold_follows_league_result(self) -> None:
        policy = bnt.FamiliarityPolicy()
        lowered = cv.tune_familiarity_threshold(policy, (8, 10), (3, 10))
        self.assertAlmostEqual(lowered.high_threshold, policy.high_threshold - cv.HIGH_THRESHOLD_STEP)
        raised = cv.tune_familiarity_threshold(policy, (3, 10), (8, 10))
        self.assertAlmostEqual(raised.high_threshold, policy.high_threshold + cv.HIGH_THRESHOLD_STEP)
        self.assertIs(cv.tune_familiarity_threshold(policy, (0, 0), (3, 10)), policy)

    def test_threshold_stays_in_bounds_and_above_low(self) -> None:
        policy = bnt.FamiliarityPolicy(high_threshold=0.5, low_threshold=0.45)
        tuned = cv.tune_familiarity_threshold(policy, (9, 10), (1, 10), step=1.0, bounds=(0.0, 1.0))
        self.assertGreaterEqual(tuned.high_threshold, tuned.low_threshold)
        self.assertEqual(tuned.high_threshold, 0.45)

    def test_invalid_tuning_inputs_are_rejected(self) -> None:
        policy = bnt.FamiliarityPolicy()
        with self.assertRaises(ValueError):
            cv.tune_familiarity_threshold(policy, (3, 2), (1, 2))
        with self.assertRaises(ValueError):
            cv.tune_familiarity_threshold(policy, (1, 2), (1, 2), step=0.0)
        with self.assertRaises(ValueError):
            cv.tune_familiarity_threshold(policy, (1, 2), (1, 2), bounds=(0.9, 0.1))


if __name__ == "__main__":
    unittest.main()
