"""yuki_search_ab.py の構成解析・得点率・採否と、C++ の match（同一 compute の対局）との連携を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_nnue  # noqa: E402
import yuki_search_ab  # noqa: E402
import yuki_same_compute  # noqa: E402
import yuki_stats  # noqa: E402
from yuki_features import FEATURE_COUNT  # noqa: E402


class SearchAbTest(unittest.TestCase):
    def test_parse_and_text_roundtrip(self) -> None:
        options = yuki_search_ab.parse_options("lmr=0,null_move=1")
        self.assertEqual(options, {"lmr": 0, "null_move": 1})
        self.assertEqual(yuki_search_ab.options_text(options), "lmr=0,null_move=1")
        with self.assertRaises(yuki_search_ab.AbError):
            yuki_search_ab.parse_options("lmr")

    def test_stats_and_verdict(self) -> None:
        self.assertEqual(yuki_stats.required_games(), 386)
        strong = yuki_stats.score_stats(260, 10, 130)
        self.assertEqual(yuki_stats.verdict(strong, 386), "adopt")
        weak = yuki_stats.score_stats(130, 10, 260)
        self.assertEqual(yuki_stats.verdict(weak, 386), "reject")
        even = yuki_stats.score_stats(200, 0, 200)
        self.assertEqual(yuki_stats.verdict(even, 386), "no_significant_difference")
        self.assertEqual(yuki_stats.verdict(yuki_stats.score_stats(30, 0, 10), 386), "insufficient_games")
        self.assertAlmostEqual(even["rate"], 0.5)

    def test_unknown_toggle_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            with contextlib.redirect_stderr(io.StringIO()):
                code = yuki_search_ab.main(["--cli", "x", "--weights", "x", "--toggles", "nothing", "--nodes", "10", "--games", "2", "--max-plies", "4", "--min-games", "2", "--out", folder])
            self.assertEqual(code, 3)

    def test_match_produces_same_compute_folders(self) -> None:
        cli = os.environ.get("KADOKA_YUKI_CLI")
        if cli is None:
            # ctest（kadoka_yuki_search_ab_test）が KADOKA_YUKI_CLI を渡して必ず実行する。
            self.skipTest("KADOKA_YUKI_CLI 未指定のため C++ との連携は ctest 側で確かめます")
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            net = yuki_nnue.Network(
                feature_count=FEATURE_COUNT, hidden_size=4, qa=100,
                feature_weights=[[(f * 3 + j) % 9 - 4 for j in range(4)] for f in range(FEATURE_COUNT)],
                feature_bias=[50, 50, 50, 50], output_weights=[30, -20, 10, 5], output_bias=0,
            )
            weights = base / "network.json"
            yuki_nnue.save_network(net, weights)
            with contextlib.redirect_stdout(io.StringIO()):
                code = yuki_search_ab.main(["--cli", cli, "--weights", str(weights), "--toggles", "lmr,futility", "--nodes", "300", "--games", "2",
                                            "--jobs", "1", "--max-plies", "16", "--min-games", "2", "--out", str(base / "out")])
            self.assertEqual(code, 0)
            report = json.loads((base / "out" / "report.json").read_text(encoding="utf-8"))
            self.assertEqual([r["toggle"] for r in report], ["lmr", "futility"])
            self.assertTrue(all(r["games"] == 2 for r in report))
            # 2つの出力フォルダは同一 compute として判定に渡せる。
            compute = yuki_same_compute.check_same_compute(base / "out" / "lmr", base / "out" / "futility")
            self.assertEqual(compute["node_limit"], 300)


if __name__ == "__main__":
    unittest.main()
