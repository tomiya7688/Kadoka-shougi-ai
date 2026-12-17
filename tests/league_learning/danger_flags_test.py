"""danger_flags.py の判定・入力検査・CLI と、adoption_gate での読込を検査する unittest。"""

from __future__ import annotations

import argparse
import contextlib
import io
import json
import sys
import tempfile
import unittest
from fractions import Fraction
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import adoption_gate  # noqa: E402
import danger_flags  # noqa: E402

THRESHOLDS = {
    "eval_drop_threshold_cp": Fraction(300),
    "material_loss_threshold": Fraction(1),
    "king_safety_drop_threshold_cp": Fraction(200),
}


# {
#   "責務": {"rec": "判定テスト用の1手の解析記録を作る（数は Fraction）"},
#   "処理": ["評価の前後・駒損・玉の安全度低下を Fraction にして辞書へ入れる"],
#   "引数": {"before": "評価値（前）", "after": "評価値（後）", "loss": "駒損", "king": "玉の安全度の低下量"},
#   "戻り値": {"record": "is_dangerous に渡す辞書"},
#   "エラー": {}
# }
def rec(before=0, after=0, loss=0, king=0) -> dict:
    return {
        "eval_before_cp": Fraction(before),
        "eval_after_cp": Fraction(after),
        "material_loss": Fraction(loss),
        "king_safety_drop_cp": Fraction(king),
    }


# {
#   "責務": {"write_jsonl": "行の辞書を JSON Lines として書き出す"},
#   "処理": ["1行1JSONで書く"],
#   "引数": {"path": "書き出し先", "rows": "辞書の配列（文字列のときはそのまま1行として書く）"},
#   "戻り値": {},
#   "エラー": {},
#   "副作用": {"path": "ファイルを作る"}
# }
def write_jsonl(path: Path, rows: list) -> None:
    with open(path, "w", encoding="utf-8") as f:
        for row in rows:
            f.write((row if isinstance(row, str) else json.dumps(row)) + "\n")


# {
#   "責務": {"run_cli": "danger_flags.main を実行し、終了コードと標準エラーを返す"},
#   "処理": ["標準エラー・標準出力を取り込む", "argparse の終了（SystemExit）も終了コードとして受ける"],
#   "引数": {"argv": "コマンドライン引数の配列"},
#   "戻り値": {"result": "（終了コード, 標準エラーの文字列）の組"},
#   "エラー": {}
# }
def run_cli(argv: list[str]) -> tuple[int, str]:
    err = io.StringIO()
    with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
        try:
            code = danger_flags.main(argv)
        except SystemExit as error:
            code = error.code
    return code, err.getvalue()


# 2局の games.jsonl。game 0 は3手、game 1 は2手。
GAMES = [
    {"game": 0, "plies": 3, "result": "a_win", "reason": "checkmate"},
    {"game": 1, "plies": 2, "result": "b_win", "reason": "time_forfeit"},
]
# 解析記録の正常系。game 0 の2手目は評価の急落、3手目は駒損、game 1 の1手目は玉の安全度低下で危険。
ANALYSIS = [
    {"game": 0, "ply": 1, "eval_before_cp": 0, "eval_after_cp": 0, "material_loss": 0, "king_safety_drop_cp": 0},
    {"game": 0, "ply": 2, "eval_before_cp": 300, "eval_after_cp": 0, "material_loss": 0, "king_safety_drop_cp": 0},
    {"game": 0, "ply": 3, "eval_before_cp": 0, "eval_after_cp": 0, "material_loss": 1, "king_safety_drop_cp": 0},
    {"game": 1, "ply": 1, "eval_before_cp": 0, "eval_after_cp": 0, "material_loss": 0, "king_safety_drop_cp": 200},
    {"game": 1, "ply": 2, "eval_before_cp": 0, "eval_after_cp": 0, "material_loss": 0, "king_safety_drop_cp": 0},
]
EXPECTED_FLAGS = {"games": [{"game": 0, "flags": [False, True, True]}, {"game": 1, "flags": [True, False]}]}


class IsDangerousTest(unittest.TestCase):
    def test_eval_drop_at_threshold_is_dangerous(self) -> None:
        self.assertTrue(danger_flags.is_dangerous(rec(before=300, after=0), THRESHOLDS))

    def test_eval_drop_below_threshold_is_not_dangerous(self) -> None:
        self.assertFalse(danger_flags.is_dangerous(rec(before=299, after=0), THRESHOLDS))

    def test_material_loss_at_threshold_is_dangerous(self) -> None:
        self.assertTrue(danger_flags.is_dangerous(rec(loss=1), THRESHOLDS))

    def test_material_loss_below_threshold_is_not_dangerous(self) -> None:
        self.assertFalse(danger_flags.is_dangerous(rec(loss=Fraction(99, 100)), THRESHOLDS))

    def test_king_safety_drop_at_threshold_is_dangerous(self) -> None:
        self.assertTrue(danger_flags.is_dangerous(rec(king=200), THRESHOLDS))

    def test_king_safety_drop_below_threshold_is_not_dangerous(self) -> None:
        self.assertFalse(danger_flags.is_dangerous(rec(king=199), THRESHOLDS))

    def test_eval_rise_is_not_a_drop(self) -> None:
        self.assertFalse(danger_flags.is_dangerous(rec(before=0, after=300), THRESHOLDS))

    def test_any_single_condition_is_enough(self) -> None:
        self.assertTrue(danger_flags.is_dangerous(rec(before=300, after=0, loss=0, king=0), THRESHOLDS))
        self.assertTrue(danger_flags.is_dangerous(rec(before=0, after=0, loss=5, king=0), THRESHOLDS))
        self.assertTrue(danger_flags.is_dangerous(rec(before=0, after=0, loss=0, king=500), THRESHOLDS))

    def test_decimal_json_value_matches_decimal_threshold(self) -> None:
        # JSON の 0.3 は 3/10 として扱い、閾値 0.3 ちょうどを危険とする。
        record = {
            "eval_before_cp": danger_flags.to_exact_number(0.3, "x"),
            "eval_after_cp": Fraction(0),
            "material_loss": Fraction(0),
            "king_safety_drop_cp": Fraction(0),
        }
        thresholds = dict(THRESHOLDS, eval_drop_threshold_cp=danger_flags.parse_threshold("0.3"))
        self.assertTrue(danger_flags.is_dangerous(record, thresholds))


class ParseThresholdTest(unittest.TestCase):
    def test_zero_is_accepted(self) -> None:
        self.assertEqual(danger_flags.parse_threshold("0"), 0)

    def test_negative_is_rejected(self) -> None:
        with self.assertRaises(argparse.ArgumentTypeError):
            danger_flags.parse_threshold("-1")

    def test_nan_and_inf_are_rejected(self) -> None:
        for text in ("nan", "inf", "-inf", "abc"):
            with self.subTest(text=text), self.assertRaises(argparse.ArgumentTypeError):
                danger_flags.parse_threshold(text)


class CliTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.folder = Path(self._tmp.name)
        self.games = self.folder / "games.jsonl"
        self.analysis = self.folder / "analysis.jsonl"
        self.out = self.folder / "flags.json"
        write_jsonl(self.games, GAMES)
        write_jsonl(self.analysis, ANALYSIS)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def argv(self, eval_drop="300", loss="1", king="200", analysis=None, games=None, out=None) -> list[str]:
        return [
            "--analysis", str(analysis or self.analysis),
            "--eval-drop-threshold-cp", eval_drop,
            "--material-loss-threshold", loss,
            "--king-safety-drop-threshold-cp", king,
            "--out", str(out or self.out),
            "--games-file", str(games or self.games),
        ]

    def test_success_writes_flags_in_ply_order(self) -> None:
        code, err = run_cli(self.argv())
        self.assertEqual(code, 0, err)
        self.assertEqual(json.loads(self.out.read_text(encoding="utf-8")), EXPECTED_FLAGS)

    def test_output_is_readable_by_adoption_gate(self) -> None:
        code, err = run_cli(self.argv())
        self.assertEqual(code, 0, err)
        stats = adoption_gate.load_danger_stats(self.folder, self.out)
        self.assertEqual(stats, {"danger_flagged": 3, "danger_moves": 5})

    def test_thresholds_are_required(self) -> None:
        for flag in ("--eval-drop-threshold-cp", "--material-loss-threshold", "--king-safety-drop-threshold-cp"):
            argv = self.argv()
            index = argv.index(flag)
            del argv[index : index + 2]
            with self.subTest(flag=flag):
                code, _ = run_cli(argv)
                self.assertEqual(code, 2)
                self.assertFalse(self.out.exists())

    def test_negative_or_nan_threshold_is_error(self) -> None:
        for bad in ("-1", "nan", "inf"):
            with self.subTest(value=bad):
                code, _ = run_cli(self.argv(loss=bad))
                self.assertEqual(code, 2)
                self.assertFalse(self.out.exists())

    def test_nan_in_analysis_is_error(self) -> None:
        write_jsonl(
            self.analysis,
            ['{"game": 0, "ply": 1, "eval_before_cp": NaN, "eval_after_cp": 0, "material_loss": 0, "king_safety_drop_cp": 0}'],
        )
        code, err = run_cli(self.argv())
        self.assertEqual(code, 2)
        self.assertIn("有限", err)
        self.assertFalse(self.out.exists())

    def test_ply_gap_is_error(self) -> None:
        rows = [r for r in ANALYSIS if not (r["game"] == 0 and r["ply"] == 2)]
        write_jsonl(self.analysis, rows)
        code, _ = run_cli(self.argv())
        self.assertEqual(code, 2)
        self.assertFalse(self.out.exists())

    def test_ply_duplicate_is_error(self) -> None:
        write_jsonl(self.analysis, ANALYSIS + [ANALYSIS[0]])
        code, _ = run_cli(self.argv())
        self.assertEqual(code, 2)
        self.assertFalse(self.out.exists())

    def test_missing_field_is_error(self) -> None:
        rows = [dict(r) for r in ANALYSIS]
        del rows[0]["material_loss"]
        write_jsonl(self.analysis, rows)
        code, _ = run_cli(self.argv())
        self.assertEqual(code, 2)

    def test_game_set_mismatch_is_error(self) -> None:
        write_jsonl(self.games, GAMES + [{"game": 2, "plies": 1, "result": "draw", "reason": "x"}])
        code, err = run_cli(self.argv())
        self.assertEqual(code, 2)
        self.assertIn("局の集合", err)
        self.assertFalse(self.out.exists())

    def test_plies_mismatch_is_error(self) -> None:
        rows = [dict(GAMES[0], plies=4), GAMES[1]]
        write_jsonl(self.games, rows)
        code, err = run_cli(self.argv())
        self.assertEqual(code, 2)
        self.assertIn("plies", err)
        self.assertFalse(self.out.exists())

    def test_existing_out_is_not_overwritten(self) -> None:
        self.out.write_text("keep", encoding="utf-8")
        code, _ = run_cli(self.argv())
        self.assertEqual(code, 2)
        self.assertEqual(self.out.read_text(encoding="utf-8"), "keep")

    def test_empty_analysis_is_error(self) -> None:
        write_jsonl(self.analysis, [])
        code, _ = run_cli(self.argv())
        self.assertEqual(code, 2)
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
