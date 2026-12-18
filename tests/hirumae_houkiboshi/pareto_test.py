"""pareto.py の非劣判定、同値の扱い、入力の検査を確かめる unittest（#308）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/hirumae_houkiboshi を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

from pareto import ParetoError, pareto_front  # noqa: E402


class ParetoFrontTest(unittest.TestCase):
    def test_dominated_candidate_is_removed(self) -> None:
        rows = [
            {"name": "fast", "latency": 1.0, "ece": 0.2},
            {"name": "slow_good", "latency": 2.0, "ece": 0.1},
            {"name": "slow_bad", "latency": 2.0, "ece": 0.3},
        ]
        # slow_bad は fast にも slow_good にも全指標で劣るので除かれる
        self.assertEqual(pareto_front(rows, ["latency", "ece"], []), ["fast", "slow_good"])

    def test_maximize_direction(self) -> None:
        rows = [
            {"name": "weak_cheap", "latency": 1.0, "strength": 0.4},
            {"name": "strong_costly", "latency": 3.0, "strength": 0.6},
            {"name": "bad", "latency": 3.0, "strength": 0.3},
        ]
        self.assertEqual(pareto_front(rows, ["latency"], ["strength"]), ["weak_cheap", "strong_costly"])

    def test_equal_candidates_are_both_kept(self) -> None:
        rows = [
            {"name": "a", "latency": 1.0},
            {"name": "b", "latency": 1.0},
        ]
        # 同じ値は互いに優越しないので、両方を残す
        self.assertEqual(pareto_front(rows, ["latency"], []), ["a", "b"])

    def test_single_candidate_is_on_front(self) -> None:
        self.assertEqual(pareto_front([{"name": "only", "latency": 0.5}], ["latency"], []), ["only"])

    def test_empty_rows_are_rejected(self) -> None:
        with self.assertRaises(ParetoError):
            pareto_front([], ["latency"], [])

    def test_no_metric_is_rejected(self) -> None:
        with self.assertRaises(ParetoError):
            pareto_front([{"name": "a"}], [], [])

    def test_duplicate_name_is_rejected(self) -> None:
        rows = [{"name": "a", "latency": 1.0}, {"name": "a", "latency": 2.0}]
        with self.assertRaises(ParetoError):
            pareto_front(rows, ["latency"], [])

    def test_missing_metric_is_rejected(self) -> None:
        rows = [{"name": "a", "latency": 1.0}]
        with self.assertRaises(ParetoError):
            pareto_front(rows, ["latency", "ece"], [])

    def test_non_finite_or_bool_metric_is_rejected(self) -> None:
        for bad in (float("nan"), float("inf"), True, "1.0"):
            rows = [{"name": "a", "latency": bad}]
            with self.assertRaises(ParetoError, msg=repr(bad)):
                pareto_front(rows, ["latency"], [])

    def test_empty_name_is_rejected(self) -> None:
        with self.assertRaises(ParetoError):
            pareto_front([{"name": "", "latency": 1.0}], ["latency"], [])


if __name__ == "__main__":
    unittest.main()
