"""番犬ヌーヌーの benchmark・（勝ち数, 対局数）の集計・gate の判定（分割 9）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import benchmark as bm  # noqa: E402


def rec(arm: str, bucket: str, result: str, fallback: int = 0, moves: int = 10) -> bm.BenchmarkRecord:
    return bm.BenchmarkRecord(arm=arm, bucket=bucket, result=result, fallback_moves=fallback, moves=moves)


class ResultTest(unittest.TestCase):
    def test_result_is_read_from_banken_side(self) -> None:
        self.assertEqual(bm.result_for_banken("a_win", True), bm.RESULT_WIN)
        self.assertEqual(bm.result_for_banken("a_win", False), bm.RESULT_LOSS)
        self.assertEqual(bm.result_for_banken("b_win", False), bm.RESULT_WIN)
        self.assertEqual(bm.result_for_banken("draw", False), bm.RESULT_DRAW)
        with self.assertRaises(ValueError):
            bm.result_for_banken("x_win", True)

    def test_record_from_game(self) -> None:
        record = bm.record_from_game({"result": "b_win"}, False, "anchor", "IN", 1, 8)
        self.assertEqual((record.result, record.arm, record.fallback_moves), ("win", "anchor", 1))

    def test_invalid_record_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            rec("other", "IN", "win")
        with self.assertRaises(ValueError):
            rec("full", "", "win")
        with self.assertRaises(ValueError):
            rec("full", "IN", "unknown")
        with self.assertRaises(ValueError):
            rec("full", "IN", "win", fallback=11, moves=10)


class CountTest(unittest.TestCase):
    def test_draw_counts_as_game_not_win(self) -> None:
        records = [rec("anchor", "IN", "win"), rec("anchor", "IN", "draw"), rec("full", "OUT", "loss")]
        self.assertEqual(bm.count_wins(records), (1, 3))
        self.assertEqual(bm.count_wins(records, lambda r: r.arm == "anchor"), (1, 2))

    def test_summary_by_arm_bucket_and_fallback(self) -> None:
        records = [
            rec("anchor", "IN", "win", fallback=0, moves=10),
            rec("anchor", "OUT", "loss", fallback=5, moves=10),
            rec("full", "IN", "win", fallback=0, moves=10),
        ]
        summary = bm.summarize_benchmark(records)
        self.assertEqual(summary["overall"], (2, 3))
        self.assertEqual(summary["by_arm"], {"anchor": (1, 2), "full": (1, 1)})
        self.assertEqual(summary["by_bucket"], {"IN": (2, 2), "OUT": (0, 1)})
        self.assertEqual(summary["fallback_rate"], 0.166667)
        self.assertEqual(bm.summarize_benchmark([])["fallback_rate"], 0.0)


class GateTest(unittest.TestCase):
    def test_gate_passes_when_all_conditions_hold(self) -> None:
        records = [rec("full", "IN", "win")] * 10 + [rec("full", "IN", "loss")] * 4
        decision = bm.gate_decision(records, bm.GateThresholds(min_games=14, min_win_rate=0.6))
        self.assertTrue(decision.passed)
        self.assertEqual((decision.wins, decision.games), (10, 14))
        self.assertEqual(decision.reasons, ())

    def test_gate_lists_every_failing_reason(self) -> None:
        records = [rec("full", "OUT", "loss", fallback=9, moves=10)]
        decision = bm.gate_decision(records, bm.GateThresholds(min_games=2, min_win_rate=0.5, max_fallback_rate=0.5))
        self.assertFalse(decision.passed)
        self.assertEqual(len(decision.reasons), 3)
        self.assertEqual(decision.fallback_rate, 0.9)

    def test_empty_records_fail_without_division_error(self) -> None:
        decision = bm.gate_decision([], bm.GateThresholds())
        self.assertFalse(decision.passed)
        self.assertEqual((decision.win_rate, decision.fallback_rate), (0.0, 0.0))

    def test_threshold_ranges_are_checked(self) -> None:
        with self.assertRaises(ValueError):
            bm.GateThresholds(min_games=0)
        with self.assertRaises(ValueError):
            bm.GateThresholds(min_win_rate=1.5)


class TuneTest(unittest.TestCase):
    def test_threshold_follows_observed_rate_within_bounds(self) -> None:
        base = bm.GateThresholds(min_win_rate=0.55)
        up = bm.tune_gate_threshold(base, (8, 10), step=0.05, bounds=(0.5, 0.7))
        self.assertAlmostEqual(up.min_win_rate, 0.6)
        down = bm.tune_gate_threshold(base, (2, 10), step=0.05, bounds=(0.5, 0.7))
        self.assertAlmostEqual(down.min_win_rate, 0.5)
        capped = bm.tune_gate_threshold(bm.GateThresholds(min_win_rate=0.7), (10, 10), step=0.05, bounds=(0.5, 0.7))
        self.assertEqual(capped.min_win_rate, 0.7)

    def test_no_games_keeps_threshold_and_input_is_not_changed(self) -> None:
        base = bm.GateThresholds(min_win_rate=0.55)
        self.assertIs(bm.tune_gate_threshold(base, (0, 0)), base)
        bm.tune_gate_threshold(base, (10, 10))
        self.assertEqual(base.min_win_rate, 0.55)

    def test_bad_inputs_are_rejected(self) -> None:
        base = bm.GateThresholds()
        with self.assertRaises(ValueError):
            bm.tune_gate_threshold(base, (3, 2))
        with self.assertRaises(ValueError):
            bm.tune_gate_threshold(base, (1, 2), step=0.0)
        with self.assertRaises(ValueError):
            bm.tune_gate_threshold(base, (1, 2), bounds=(0.8, 0.2))


if __name__ == "__main__":
    unittest.main()
