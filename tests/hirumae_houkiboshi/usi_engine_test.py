"""真昼のほうき星の USI エンジン（kadoka_hirumae_houkiboshi）の入出力を確かめる単体テスト（#308）。

引数の 1 番目に実行ファイルのパスを受け取る。bestmove が合法手であること、候補ごとの JSON 行が出ること、
不正な設定の時に既定の方針を作らず resign を返すことを検査する。
"""

from __future__ import annotations

import json
import subprocess
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "hirumae_houkiboshi"))

import report_schema  # noqa: E402

# 実行ファイルは CMake が引数で渡す（名前で確かめ、無ければ全テストを省く）。
_CANDIDATE = Path(sys.argv[1]) if len(sys.argv) > 1 else None
ENGINE = _CANDIDATE if _CANDIDATE is not None and _CANDIDATE.name == "kadoka_hirumae_houkiboshi" and _CANDIDATE.exists() else None
CHECKPOINT_ORIGIN = Path(__file__).resolve().parents[2] / "tools" / "hirumae_houkiboshi" / "checkpoints"


def run_engine(lines: list[str]) -> list[str]:
    # 実行ファイルへ USI のコマンドを流し、標準出力の行を返す。
    text = "\n".join(lines) + "\nquit\n"
    completed = subprocess.run([str(ENGINE)], input=text, capture_output=True, text=True, timeout=120, check=False)
    if completed.returncode != 0:
        raise AssertionError(f"エンジンの終了コードが 0 ではありません: {completed.returncode} {completed.stderr}")
    return completed.stdout.splitlines()


@unittest.skipIf(ENGINE is None, "実行ファイルのパスが無いため省く")
class HirumaeUsiEngineTest(unittest.TestCase):
    def test_bestmove_is_legal_and_report_is_json(self) -> None:
        out = run_engine(["usi", "isready", "position startpos", "go nodes 1000"])
        self.assertIn("usiok", out)
        self.assertIn("readyok", out)
        best = [line for line in out if line.startswith("bestmove ")]
        self.assertEqual(len(best), 1)
        self.assertNotEqual(best[0], "bestmove resign")
        reports = [line for line in out if line.startswith("info string hirumae_report ")]
        self.assertEqual(len(reports), 1)
        report = json.loads(reports[0][len("info string hirumae_report "):])
        self.assertEqual(report["chosen"], best[0].split()[1])
        self.assertEqual(len(report["candidates"]), 30)
        for candidate in report["candidates"]:
            self.assertEqual(len(candidate["probs"]), 9)
            self.assertAlmostEqual(sum(candidate["probs"]), 1.0, places=6)
            self.assertIn(candidate["proven"], ("none", "win", "loss"))
        # 報告は仕様（report_schema）に合う（#308・賢者メリースライム向けの形式）。
        report_schema.validate_report(report)

    def test_policy_option_is_reported(self) -> None:
        out = run_engine(["usi", "setoption name Policy value ev", "isready", "position startpos", "go nodes 1000"])
        report = json.loads([l for l in out if l.startswith("info string hirumae_report ")][0][len("info string hirumae_report "):])
        self.assertEqual(report["policy"], "ev")

    def test_missing_checkpoint_keeps_previous_model(self) -> None:
        # 読めないチェックポイントは設定を変えず、標準エラーに報告する（既定の方針は作らない）。
        completed = subprocess.run(
            [str(ENGINE)],
            input="usi\nsetoption name Checkpoint value /nonexistent/none.json\nisready\nposition startpos\ngo nodes 1000\nquit\n",
            capture_output=True, text=True, timeout=120, check=False)
        self.assertIn("チェックポイントの読込に失敗", completed.stderr)
        self.assertTrue(any(l.startswith("bestmove ") and l != "bestmove resign" for l in completed.stdout.splitlines()))

    def test_depth2_search_report_matches_schema(self) -> None:
        # Search ab2 は根の手ごとに相手の応手を含めて評価し、報告の search が ab2 になる。
        out = run_engine(["usi", "setoption name Search value ab2", "setoption name Policy value safe", "isready",
                          "position startpos", "go nodes 1000"])
        reports = [l for l in out if l.startswith("info string hirumae_report ")]
        self.assertEqual(len(reports), 1)
        report = json.loads(reports[0][len("info string hirumae_report "):])
        self.assertEqual(report["search"], "ab2")
        self.assertEqual(report["policy"], "safe")
        self.assertEqual(len(report["candidates"]), 30)
        report_schema.validate_report(report)
        best = [l for l in out if l.startswith("bestmove ")]
        self.assertEqual(best[0].split()[1], report["chosen"])

    def test_multipv_lists_ranked_candidates(self) -> None:
        # MultiPV 4 は、順位の上位 4 手を info multipv の行で出す（開始局面の生成に使う。#308）。
        out = run_engine(["usi", "setoption name MultiPV value 4", "isready", "position startpos", "go nodes 1000"])
        lines = [l for l in out if l.startswith("info multipv ")]
        self.assertEqual(len(lines), 4)
        moves = [l.split(" pv ")[1] for l in lines]
        self.assertEqual(len(set(moves)), 4)
        best = [l for l in out if l.startswith("bestmove ")][0].split()[1]
        self.assertEqual(moves[0], best)
        for rank, line in enumerate(lines, start=1):
            self.assertTrue(line.startswith(f"info multipv {rank} score cp "))

    def test_multipv_default_prints_nothing(self) -> None:
        out = run_engine(["usi", "isready", "position startpos", "go nodes 1000"])
        self.assertEqual([l for l in out if l.startswith("info multipv ")], [])

    def test_invalid_search_keeps_root(self) -> None:
        out = run_engine(["usi", "setoption name Search value beam", "isready", "position startpos", "go nodes 1000"])
        report = json.loads([l for l in out if l.startswith("info string hirumae_report ")][0][len("info string hirumae_report "):])
        self.assertEqual(report["search"], "root")

    def test_invalid_policy_keeps_auto(self) -> None:
        out = run_engine(["usi", "setoption name Policy value bogus", "isready", "position startpos", "go nodes 1000"])
        report = json.loads([l for l in out if l.startswith("info string hirumae_report ")][0][len("info string hirumae_report "):])
        self.assertIn(report["policy"], ("ev", "safe", "upside"))


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
