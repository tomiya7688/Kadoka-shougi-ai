"""yuki_same_compute.py の試験（#517）。合成の登録記録と合成の対局件数だけを使う（仮の値（#517））。"""

from __future__ import annotations

import io
import json
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

import yuki_same_compute as ysc

# 仮の値（#517）: 合成の設定 hash。実際の config hash ではない。
HASH_A = "sha256:" + "a" * 64
HASH_B = "sha256:" + "b" * 64
WEIGHT_NEW = "sha256:" + "1" * 64
WEIGHT_OLD = "sha256:" + "2" * 64


def make_record(weight: str, time_control: str = HASH_A, search: str = HASH_B) -> dict:
    return {
        "weight_sha256": weight,
        "search_config_hash": search,
        "orchestrator_config_hash": HASH_A,
        "time_control_config_hash": time_control,
    }


class WilsonIntervalTest(unittest.TestCase):
    def test_empty_games_gives_full_range(self) -> None:
        result = ysc.wilson_interval(0, 0, 0)
        self.assertEqual(result["games"], 0)
        self.assertEqual((result["ci_low"], result["ci_high"]), (0.0, 1.0))

    def test_draws_count_as_half_win(self) -> None:
        result = ysc.wilson_interval(0, 10, 0)
        self.assertAlmostEqual(result["win_rate"], 0.5)

    def test_interval_stays_within_zero_and_one(self) -> None:
        result = ysc.wilson_interval(400, 0, 0)
        self.assertGreaterEqual(result["ci_low"], 0.0)
        self.assertLessEqual(result["ci_high"], 1.0)

    def test_negative_count_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            ysc.wilson_interval(-1, 0, 0)


class VerdictTest(unittest.TestCase):
    def test_too_few_games_is_insufficient_even_when_clear(self) -> None:
        self.assertEqual(ysc.verdict_of(ysc.MIN_COMPARISON_GAMES - 1, 0.9, 1.0), ysc.VERDICT_INSUFFICIENT)

    def test_clear_win_and_loss_and_undecided(self) -> None:
        n = ysc.MIN_COMPARISON_GAMES
        self.assertEqual(ysc.verdict_of(n, 0.55, 0.7), ysc.VERDICT_NEW_BETTER)
        self.assertEqual(ysc.verdict_of(n, 0.3, 0.45), ysc.VERDICT_NEW_WORSE)
        self.assertEqual(ysc.verdict_of(n, 0.4, 0.6), ysc.VERDICT_UNDECIDED)

    def test_sixty_percent_over_400_games_is_better(self) -> None:
        result = ysc.wilson_interval(240, 0, 160)
        self.assertEqual(
            ysc.verdict_of(int(result["games"]), result["ci_low"], result["ci_high"]),
            ysc.VERDICT_NEW_BETTER,
        )

    def test_even_split_over_400_games_is_undecided(self) -> None:
        result = ysc.wilson_interval(200, 0, 200)
        self.assertEqual(
            ysc.verdict_of(int(result["games"]), result["ci_low"], result["ci_high"]),
            ysc.VERDICT_UNDECIDED,
        )


class SameComputeTest(unittest.TestCase):
    def test_same_settings_and_different_weights_pass(self) -> None:
        self.assertEqual(ysc.judge_same_compute(make_record(WEIGHT_NEW), make_record(WEIGHT_OLD)), [])

    def test_different_time_control_is_rejected(self) -> None:
        problems = ysc.judge_same_compute(make_record(WEIGHT_NEW), make_record(WEIGHT_OLD, time_control=HASH_B))
        self.assertTrue(any("time_control_config_hash" in problem for problem in problems))

    def test_different_search_is_rejected(self) -> None:
        problems = ysc.judge_same_compute(make_record(WEIGHT_NEW), make_record(WEIGHT_OLD, search=HASH_A))
        self.assertTrue(any("search_config_hash" in problem for problem in problems))

    def test_missing_field_is_rejected(self) -> None:
        old = make_record(WEIGHT_OLD)
        del old["search_config_hash"]
        problems = ysc.judge_same_compute(make_record(WEIGHT_NEW), old)
        self.assertTrue(any("search_config_hash が登録記録にありません" in problem for problem in problems))

    def test_same_weight_is_rejected(self) -> None:
        problems = ysc.judge_same_compute(make_record(WEIGHT_NEW), make_record(WEIGHT_NEW))
        self.assertTrue(any("同じ重み" in problem for problem in problems))


class CliTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.new_path = self.dir / "new.json"
        self.old_path = self.dir / "old.json"
        self.new_path.write_text(json.dumps(make_record(WEIGHT_NEW)), encoding="utf-8")
        self.old_path.write_text(json.dumps(make_record(WEIGHT_OLD)), encoding="utf-8")

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def run_cli(self, *extra: str) -> tuple[int, str, str]:
        out, err = io.StringIO(), io.StringIO()
        args = ["--new-record", str(self.new_path), "--old-record", str(self.old_path), *extra]
        with redirect_stdout(out), redirect_stderr(err):
            code = ysc.main(args)
        return code, out.getvalue(), err.getvalue()

    def test_clear_win_prints_verdict_and_exits_zero(self) -> None:
        code, out, _ = self.run_cli("--wins", "240", "--draws", "0", "--losses", "160")
        self.assertEqual(code, ysc.EXIT_OK)
        self.assertEqual(json.loads(out)["verdict"], ysc.VERDICT_NEW_BETTER)

    def test_too_few_games_still_exits_zero_with_insufficient(self) -> None:
        code, out, _ = self.run_cli("--wins", "3", "--draws", "0", "--losses", "1")
        self.assertEqual(code, ysc.EXIT_OK)
        self.assertEqual(json.loads(out)["verdict"], ysc.VERDICT_INSUFFICIENT)

    def test_negative_count_exits_one(self) -> None:
        code, _, err = self.run_cli("--wins", "-1", "--draws", "0", "--losses", "0")
        self.assertEqual(code, ysc.EXIT_INVALID)
        self.assertIn("負にできません", err)

    def test_different_compute_exits_one(self) -> None:
        self.old_path.write_text(json.dumps(make_record(WEIGHT_OLD, search=HASH_A)), encoding="utf-8")
        code, out, err = self.run_cli("--wins", "240", "--draws", "0", "--losses", "160")
        self.assertEqual(code, ysc.EXIT_INVALID)
        self.assertEqual(out, "")
        self.assertIn("search_config_hash", err)

    def test_unreadable_record_exits_one(self) -> None:
        self.old_path.write_text("[1, 2]", encoding="utf-8")
        code, _, err = self.run_cli("--wins", "1", "--draws", "0", "--losses", "0")
        self.assertEqual(code, ysc.EXIT_INVALID)
        self.assertIn("JSON オブジェクト", err)


if __name__ == "__main__":
    unittest.main()
