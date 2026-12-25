"""番犬ヌーヌーの benchmark・（勝ち数, 対局数）の集計・gate の判定（分割 9）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import contextlib
import io
import json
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



def annotation(game: int, banken_is_a: bool = True, bucket: str = "CORE", fallback: int = 0, moves: int = 10) -> dict:
    return {"game": game, "banken_is_a": banken_is_a, "arm": "full", "bucket": bucket, "fallback_moves": fallback, "moves": moves}


class LeagueJoinTest(unittest.TestCase):
    def test_games_and_annotations_join_into_banken_records(self) -> None:
        games = [{"game": 1, "result": "a_win"}, {"game": 2, "result": "b_win"}, {"game": 3, "result": "draw"}]
        notes = [annotation(1, True, "CORE"), annotation(2, False, "FRINGE", fallback=3), annotation(3, True, "OUTSIDE")]
        records = bm.records_from_league(games, notes)
        self.assertEqual([r.result for r in records], ["win", "win", "draw"])
        self.assertEqual([r.bucket for r in records], ["CORE", "FRINGE", "OUTSIDE"])
        self.assertEqual(records[1].fallback_moves, 3)

    def test_missing_annotation_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.records_from_league([{"game": 1, "result": "a_win"}], [])

    def test_extra_annotation_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.records_from_league([], [annotation(5)])

    def test_duplicate_game_or_annotation_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.records_from_league([{"game": 1, "result": "a_win"}, {"game": 1, "result": "b_win"}], [annotation(1)])
        with self.assertRaises(ValueError):
            bm.records_from_league([{"game": 1, "result": "a_win"}], [annotation(1), annotation(1)])

    def test_bad_annotation_fields_are_rejected(self) -> None:
        games = [{"game": 1, "result": "a_win"}]
        bad_rows = [
            {**annotation(1), "fallback_moves": "1"},
            {**annotation(1), "moves": True},
            {**annotation(1), "banken_is_a": 1},
            {**annotation(1), "bucket": ""},
            {**annotation(1), "fallback_moves": 11, "moves": 10},
        ]
        for row in bad_rows:
            with self.subTest(row=row), self.assertRaises(ValueError):
                bm.records_from_league(games, [row])

    def test_unknown_result_symbol_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.records_from_league([{"game": 1, "result": "x"}], [annotation(1)])


class JsonlAndCliTest(unittest.TestCase):
    def write_league(self, directory: Path, baseline: str, wins: dict[str, tuple[int, int]]) -> None:
        # 各領域の勝ち数・負け数から games.jsonl と区分の JSONL を作る（対局番号は 1 から連番）。
        games: list[dict] = []
        notes: list[dict] = []
        number = 0
        for zone, (win_count, loss_count) in wins.items():
            for result, count in (("a_win", win_count), ("b_win", loss_count)):
                for _ in range(count):
                    number += 1
                    games.append({"game": number, "result": result})
                    notes.append({"game": number, "banken_is_a": True, "arm": "full", "bucket": zone, "fallback_moves": 0, "moves": 10})
        (directory / f"{baseline}_games.jsonl").write_text("\n".join(json.dumps(g) for g in games) + "\n", encoding="utf-8")
        (directory / f"{baseline}_annotations.jsonl").write_text("\n".join(json.dumps(n) for n in notes) + "\n", encoding="utf-8")

    def argv(self, directory: Path) -> list[str]:
        args: list[str] = []
        for baseline in bm.BASELINES:
            flag = baseline.replace("_", "-")
            args += [f"--{flag}-games", str(directory / f"{baseline}_games.jsonl"), f"--{flag}-annotations", str(directory / f"{baseline}_annotations.jsonl")]
        return args

    def run_main(self, args: list[str]) -> tuple[int, str]:
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            code = bm.main(args)
        return code, out.getvalue()

    def test_load_jsonl_skips_blank_lines_and_reports_bad_line(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ok.jsonl"
            path.write_text('{"game": 1}\n\n{"game": 2}\n', encoding="utf-8")
            self.assertEqual([row["game"] for row in bm.load_jsonl(path)], [1, 2])
            path.write_text('{"game": 1}\n[1]\n', encoding="utf-8")
            with self.assertRaises(ValueError):
                bm.load_jsonl(path)
            path.write_text('{"game": \n', encoding="utf-8")
            with self.assertRaises(ValueError):
                bm.load_jsonl(path)

    def test_cli_passes_and_writes_report(self) -> None:
        winning = {"CORE": (15, 5), "FRINGE": (12, 8), "OUTSIDE": (12, 8)}
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            for baseline in bm.BASELINES:
                self.write_league(directory, baseline, winning)
            out_path = directory / "report.json"
            code, _ = self.run_main(self.argv(directory) + ["--out", str(out_path)])
            self.assertEqual(code, 0)
            report = json.loads(out_path.read_text(encoding="utf-8"))
            self.assertTrue(report["passed"])
            self.assertGreater(report["elo_deltas"]["normal_learning/CORE"], 20.0)
            # 3 領域の勝ち数は 15 + 12 + 12 = 39、対局数は 20 × 3 = 60
            self.assertEqual(report["summary"]["opening_provider_only"]["overall"], [39, 60])

    def test_cli_fails_with_exit_one_when_core_loses(self) -> None:
        losing = {"CORE": (5, 15), "FRINGE": (12, 8), "OUTSIDE": (12, 8)}
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            for baseline in bm.BASELINES:
                self.write_league(directory, baseline, losing)
            code, out = self.run_main(self.argv(directory))
            self.assertEqual(code, 1)
            self.assertFalse(json.loads(out)["passed"])

    def test_cli_reports_bad_input_with_exit_two(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            code, _ = self.run_main(self.argv(directory))
            self.assertEqual(code, 2)


class ZoneForStateTest(unittest.TestCase):
    # 縄張りの段階から領域への対応（IN→CORE・NEAR→FRINGE・OUT→OUTSIDE）と、対応の無い段階の拒否を検査する。
    # {"処理": ["3 つの段階を領域に対応させる", "ROUTE と未知の値は ValueError にする"]}
    def test_in_near_out_map_to_zones(self) -> None:
        self.assertEqual(bm.zone_for_state("IN_TERRITORY"), "CORE")
        self.assertEqual(bm.zone_for_state("NEAR_TERRITORY"), "FRINGE")
        self.assertEqual(bm.zone_for_state("OUT_OF_TERRITORY"), "OUTSIDE")

    def test_route_and_unknown_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            bm.zone_for_state("ROUTE")
        with self.assertRaises(ValueError):
            bm.zone_for_state("UNKNOWN")


if __name__ == "__main__":
    unittest.main()
