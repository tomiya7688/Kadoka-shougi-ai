"""tools/human_policy/human_policy_core.py を合成データで検査する unittest。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

# tools/human_policy を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "human_policy"))

import human_policy_core as core  # noqa: E402


# {
#   "責務": {"make_record": "検査用の合成対局記録を作る"},
#   "処理": ["既定の人間同士・棋譜あり・棋力の対局を作る", "与えられた項目で上書きする"],
#   "引数": {"overrides": "上書きする項目"},
#   "戻り値": {"record": "合成対局記録"}
# }
def make_record(**overrides) -> dict:
    record = {
        "sente_kind": "human",
        "gote_kind": "human",
        "moves": ["7g7f", "3c3d"],
        "sente_strength": 1500.0,
        "gote_strength": 1520.0,
        "result": "sente_win",
    }
    record.update(overrides)
    return record


class FilterHumanGamesTest(unittest.TestCase):
    def test_keeps_only_human_vs_human_with_moves(self) -> None:
        records = [
            make_record(),
            make_record(gote_kind="bot"),
            make_record(sente_kind="unknown"),
            make_record(moves=[]),
        ]
        kept, rejected = core.filter_human_games(records)
        self.assertEqual(len(kept), 1)
        self.assertIs(kept[0], records[0])
        self.assertEqual(rejected, {"not_human": 2, "no_moves": 1})

    def test_missing_kind_is_rejected_as_not_human(self) -> None:
        kept, rejected = core.filter_human_games([{"moves": ["7g7f"]}])
        self.assertEqual(kept, [])
        self.assertEqual(rejected, {"not_human": 1, "no_moves": 0})


class AssignLevelTest(unittest.TestCase):
    BOUNDARIES = [1200.0, 1600.0, 2000.0]

    def test_levels_follow_boundaries(self) -> None:
        self.assertEqual(core.assign_level(1000.0, self.BOUNDARIES), 1)
        self.assertEqual(core.assign_level(1200.0, self.BOUNDARIES), 2)
        self.assertEqual(core.assign_level(1599.9, self.BOUNDARIES), 2)
        self.assertEqual(core.assign_level(1600.0, self.BOUNDARIES), 3)
        self.assertEqual(core.assign_level(2500.0, self.BOUNDARIES), 4)

    def test_unsorted_or_duplicate_boundaries_raise(self) -> None:
        with self.assertRaises(ValueError):
            core.assign_level(1000.0, [1600.0, 1200.0, 2000.0])
        with self.assertRaises(ValueError):
            core.assign_level(1000.0, [1200.0, 1200.0, 2000.0])

    def test_same_level_game(self) -> None:
        self.assertEqual(core.same_level_game(make_record(), self.BOUNDARIES), 2)
        mixed = make_record(sente_strength=1300.0, gote_strength=1700.0)
        self.assertIsNone(core.same_level_game(mixed, self.BOUNDARIES))


class BenchmarkMetricsTest(unittest.TestCase):
    POLICIES = [
        {"7g7f": 0.6, "2g2f": 0.3, "6i7h": 0.1},
        {"3c3d": 0.5, "8c8d": 0.5},
    ]

    def test_topk_accuracy(self) -> None:
        targets = ["2g2f", "8c8d"]
        self.assertAlmostEqual(core.topk_accuracy(self.POLICIES, targets, 1), 0.0)
        self.assertAlmostEqual(core.topk_accuracy(self.POLICIES, targets, 2), 1.0)
        self.assertAlmostEqual(core.topk_accuracy(self.POLICIES, ["7g7f", "9c9d"], 1), 0.5)

    def test_topk_accuracy_edge_cases(self) -> None:
        self.assertEqual(core.topk_accuracy([], [], 3), 0.0)
        with self.assertRaises(ValueError):
            core.topk_accuracy(self.POLICIES, ["7g7f", "3c3d"], 0)
        with self.assertRaises(ValueError):
            core.topk_accuracy(self.POLICIES, ["7g7f"], 1)

    def test_mean_cross_entropy(self) -> None:
        loss = core.mean_cross_entropy(self.POLICIES, ["7g7f", "3c3d"])
        expected = (-math.log(0.6) - math.log(0.5)) / 2
        self.assertAlmostEqual(loss, expected)

    def test_zero_probability_target_is_finite(self) -> None:
        loss = core.mean_cross_entropy(self.POLICIES, ["9c9d", "3c3d"])
        self.assertTrue(math.isfinite(loss))
        self.assertAlmostEqual(loss, (-math.log(1e-12) - math.log(0.5)) / 2)

    def test_cross_entropy_edge_cases(self) -> None:
        self.assertEqual(core.mean_cross_entropy([], []), 0.0)
        with self.assertRaises(ValueError):
            core.mean_cross_entropy(self.POLICIES, ["7g7f"])


if __name__ == "__main__":
    unittest.main()
