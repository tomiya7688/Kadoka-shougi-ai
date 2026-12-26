"""番犬ヌーヌーの benchmark・（勝ち数, 対局数）の集計・gate の判定（分割 9）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import tempfile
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


def zone_records(zone: str, wins: int, losses: int, draws: int = 0) -> list[bm.BenchmarkRecord]:
    return (
        [rec("full", zone, bm.RESULT_WIN) for _ in range(wins)]
        + [rec("full", zone, bm.RESULT_LOSS) for _ in range(losses)]
        + [rec("full", zone, bm.RESULT_DRAW) for _ in range(draws)]
    )


def both_baselines(records: list[bm.BenchmarkRecord]) -> dict[str, list[bm.BenchmarkRecord]]:
    return {name: list(records) for name in bm.BASELINES}


class EloTest(unittest.TestCase):
    def test_even_record_is_zero_and_draw_counts_half(self) -> None:
        self.assertEqual(bm.elo_delta(zone_records("CORE", 5, 5)), 0.0)
        self.assertEqual(bm.elo_delta(zone_records("CORE", 0, 0, 2)), 0.0)

    def test_sign_follows_result_and_is_finite_for_all_wins(self) -> None:
        self.assertGreater(bm.elo_delta(zone_records("CORE", 8, 2)), 0.0)
        self.assertLess(bm.elo_delta(zone_records("CORE", 2, 8)), 0.0)
        self.assertTrue(-1e6 < bm.elo_delta(zone_records("CORE", 10, 0)) < 1e6)

    def test_no_games_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.elo_delta([])


class SupremacyTest(unittest.TestCase):
    def setUp(self) -> None:
        self.thresholds = bm.GateThresholds(min_games=4)

    def winning_all_zones(self) -> list[bm.BenchmarkRecord]:
        # CORE は 15 勝 5 敗（Elo 差は約 +180）、FRINGE と OUTSIDE は 6 勝 4 敗（約 +64）で、いずれも条件を満たす。
        return zone_records("CORE", 15, 5) + zone_records("FRINGE", 6, 4) + zone_records("OUTSIDE", 6, 4)

    def test_passes_when_every_zone_beats_both_baselines(self) -> None:
        decision = bm.supremacy_decision(both_baselines(self.winning_all_zones()), self.thresholds)
        self.assertTrue(decision.passed)
        self.assertEqual(decision.reasons, ())
        self.assertGreater(decision.elo_deltas[("normal_learning", "FRINGE")], 0.0)

    def test_core_below_margin_fails_even_if_positive(self) -> None:
        # 11 勝 9 敗は Elo 差が約 +33 で、CORE の margin 20 は超えるが、margin を 100 にすると落ちる。
        records = zone_records("CORE", 11, 9) + zone_records("FRINGE", 6, 4) + zone_records("OUTSIDE", 6, 4)
        self.assertTrue(bm.supremacy_decision(both_baselines(records), self.thresholds, 20.0).passed)
        decision = bm.supremacy_decision(both_baselines(records), self.thresholds, 100.0)
        self.assertFalse(decision.passed)
        self.assertTrue(any("CORE" in reason and "margin" in reason for reason in decision.reasons))

    def test_non_core_zone_needs_positive_delta(self) -> None:
        records = zone_records("CORE", 15, 5) + zone_records("FRINGE", 4, 6) + zone_records("OUTSIDE", 6, 4)
        decision = bm.supremacy_decision(both_baselines(records), self.thresholds)
        self.assertFalse(decision.passed)
        self.assertTrue(any("FRINGE" in reason and "0 以下" in reason for reason in decision.reasons))

    def test_too_few_games_is_listed_as_none_and_fails(self) -> None:
        records = zone_records("CORE", 15, 5) + zone_records("FRINGE", 1, 1) + zone_records("OUTSIDE", 6, 4)
        decision = bm.supremacy_decision(both_baselines(records), self.thresholds)
        self.assertFalse(decision.passed)
        self.assertIsNone(decision.elo_deltas[("opening_provider_only", "FRINGE")])
        self.assertTrue(any("対局数が足りません" in reason for reason in decision.reasons))

    def test_one_failing_baseline_fails_the_whole_gate(self) -> None:
        records_by_baseline = both_baselines(self.winning_all_zones())
        records_by_baseline["opening_provider_only"] = zone_records("CORE", 2, 8) + zone_records("FRINGE", 2, 8) + zone_records("OUTSIDE", 2, 8)
        decision = bm.supremacy_decision(records_by_baseline, self.thresholds)
        self.assertFalse(decision.passed)
        self.assertTrue(all(reason.startswith("opening_provider_only") for reason in decision.reasons))

    def test_wrong_baseline_set_or_zone_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.supremacy_decision({"normal_learning": []}, self.thresholds)
        bad = both_baselines([rec("full", "CENTER", bm.RESULT_WIN)])
        with self.assertRaises(ValueError):
            bm.supremacy_decision(bad, self.thresholds)


class LeagueJoinTest(unittest.TestCase):
    # {
    #   "責務": {"note": "区分の辞書（annotations の 1 件）を作る"},
    #   "引数": {"banken_is_a": "番犬が a 側か", "arm": "開始の種類", "bucket": "領域", "fallback": "fallback の手数", "moves": "番犬の手数"},
    #   "戻り値": {"note": "区分の辞書"}
    # }
    def note(self, banken_is_a: bool = True, bucket: str = "CORE", arm: str = "full", fallback: int = 1, moves: int = 10) -> dict[str, object]:
        return {"banken_is_a": banken_is_a, "arm": arm, "bucket": bucket, "fallback_moves": fallback, "moves": moves}

    def test_records_follow_game_order_and_banken_side(self) -> None:
        games = [{"game": 1, "result": "a_win"}, {"game": 2, "result": "b_win"}, {"game": 3, "result": "draw"}]
        annotations = {1: self.note(True), 2: self.note(False, "FRINGE", "anchor"), 3: self.note(True, "OUTSIDE")}
        records = bm.records_from_league(games, annotations)
        self.assertEqual([r.result for r in records], [bm.RESULT_WIN, bm.RESULT_WIN, bm.RESULT_DRAW])
        self.assertEqual([r.bucket for r in records], ["CORE", "FRINGE", "OUTSIDE"])
        self.assertEqual(records[1].arm, "anchor")

    def test_missing_annotation_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.records_from_league([{"game": 9, "result": "draw"}], {})

    def test_duplicate_game_number_is_rejected(self) -> None:
        games = [{"game": 1, "result": "draw"}, {"game": 1, "result": "a_win"}]
        with self.assertRaises(ValueError):
            bm.records_from_league(games, {1: self.note()})

    def test_incomplete_annotation_is_rejected(self) -> None:
        incomplete = {"banken_is_a": True, "arm": "full", "bucket": "CORE"}
        with self.assertRaises(ValueError):
            bm.records_from_league([{"game": 1, "result": "draw"}], {1: incomplete})

    def test_invalid_fallback_is_rejected_by_record_check(self) -> None:
        with self.assertRaises(ValueError):
            bm.records_from_league([{"game": 1, "result": "draw"}], {1: self.note(fallback=11, moves=10)})

    def test_load_games_jsonl_skips_blank_lines_and_rejects_bad_lines(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            good = Path(tmp) / "games.jsonl"
            good.write_text('{"game": 1, "result": "a_win"}\n\n{"game": 2, "result": "draw"}\n', encoding="utf-8")
            games = bm.load_games_jsonl(str(good))
            self.assertEqual([g["game"] for g in games], [1, 2])
            bad = Path(tmp) / "bad.jsonl"
            bad.write_text("not json\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                bm.load_games_jsonl(str(bad))
            not_object = Path(tmp) / "list.jsonl"
            not_object.write_text("[1, 2]\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                bm.load_games_jsonl(str(not_object))


if __name__ == "__main__":
    unittest.main()
