"""adoption_gate.py の判定と CLI を検査する unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import adoption_gate  # noqa: E402

RESULT_KEYS = {
    "decision",
    "metric",
    "before_value",
    "after_value",
    "gain",
    "games_before",
    "games_after",
    "reason",
}


# {
#   "責務": {"write_case": "合成した summary.json と games.jsonl を、フォルダに書き出す"},
#   "処理": ["局の結果から a_win・b_win・draw を数える", "games.jsonl を1局1行で書く", "summary.json を書く"],
#   "引数": {"folder": "書き出し先フォルダ", "games": "(result, reason) の配列"},
#   "戻り値": {"summary_path": "書き出した summary.json のパス"},
#   "副作用": {"folder": "summary.json と games.jsonl を作る"}
# }
def write_case(folder: Path, games: list[tuple[str, str]]) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    rows = [{"game": i, "result": r, "reason": reason} for i, (r, reason) in enumerate(games)]
    with open(folder / "games.jsonl", "w", encoding="utf-8") as f:
        for row in rows:
            f.write(json.dumps(row, ensure_ascii=False) + "\n")
    summary = {
        "games": len(games),
        "a_win": sum(1 for r, _ in games if r == "a_win"),
        "b_win": sum(1 for r, _ in games if r == "b_win"),
        "draw": sum(1 for r, _ in games if r == "draw"),
    }
    summary_path = folder / "summary.json"
    with open(summary_path, "w", encoding="utf-8") as f:
        json.dump(summary, f, ensure_ascii=False, indent=2)
    return summary_path


# {
#   "責務": {"run_cli": "CLI を実行し、終了コード・標準出力・標準エラーを返す"},
#   "処理": ["標準出力と標準エラーを捕捉する", "argparse の終了(SystemExit)を終了コードへ変換する"],
#   "引数": {"argv": "CLI へ渡す引数"},
#   "戻り値": {"result": "(終了コード, 標準出力, 標準エラー)"}
# }
def run_cli(argv: list[str]) -> tuple[int, str, str]:
    out = io.StringIO()
    err = io.StringIO()
    code = 0
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            code = adoption_gate.main(argv)
        except SystemExit as exc:
            code = int(exc.code) if isinstance(exc.code, int) else 2
    return code, out.getvalue(), err.getvalue()


# 勝率 4/10 → 6/10 の学習前後（a_win と b_win のみ）。
WIN_BEFORE = [("a_win", "win")] * 4 + [("b_win", "win")] * 6
WIN_AFTER = [("a_win", "win")] * 6 + [("b_win", "win")] * 4
# 時間切れ負け（a が時間切れで負けた局）3/10 → 1/10。
TF_BEFORE = [("b_win", "time_forfeit")] * 3 + [("a_win", "win")] * 7
TF_AFTER = [("b_win", "time_forfeit")] * 1 + [("a_win", "win")] * 9


class AdoptionGateTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "各テストで使う一時ディレクトリを用意する"},
    #   "処理": ["一時ディレクトリを作る"],
    #   "副作用": {"テスト用ディレクトリ": "tearDown まで残る一時ディレクトリを作る"}
    # }
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)

    # {
    #   "責務": {"tearDown": "一時ディレクトリを削除する"},
    #   "処理": ["一時ディレクトリを片付ける"],
    #   "副作用": {"テスト用ディレクトリ": "削除する"}
    # }
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {
    #   "責務": {"judge_case": "学習前後の結果を書き出し、CLI を実行する"},
    #   "処理": ["before と after の合成データを作る", "CLI を指標・min-gain・min-games 付きで実行する"],
    #   "引数": {"before": "学習前の局結果", "after": "学習後の局結果", "metric": "指標名", "min_gain": "min-gain の文字列", "min_games": "min-games の文字列"},
    #   "戻り値": {"result": "(終了コード, 標準出力, 標準エラー)"}
    # }
    def judge_case(self, before, after, metric, min_gain="0.1", min_games="10"):
        b = write_case(self.root / "before", before)
        a = write_case(self.root / "after", after)
        return run_cli(
            [
                "--before", str(b),
                "--after", str(a),
                "--metric", metric,
                "--min-gain", min_gain,
                "--min-games", min_games,
            ]
        )

    def test_win_rate_improvement_is_adopted(self) -> None:
        code, out, _ = self.judge_case(WIN_BEFORE, WIN_AFTER, "win_rate")
        self.assertEqual(code, 0)
        data = json.loads(out)
        self.assertEqual(set(data), RESULT_KEYS)
        self.assertEqual(data["decision"], "adopt")
        self.assertAlmostEqual(data["before_value"], 0.4)
        self.assertAlmostEqual(data["after_value"], 0.6)
        self.assertAlmostEqual(data["gain"], 0.2)
        self.assertEqual(data["games_before"], 10)
        self.assertEqual(data["games_after"], 10)

    def test_win_rate_decrease_is_rejected(self) -> None:
        code, out, _ = self.judge_case(WIN_AFTER, WIN_BEFORE, "win_rate")
        self.assertEqual(code, 1)
        self.assertEqual(json.loads(out)["decision"], "reject")

    def test_gain_below_min_gain_is_rejected(self) -> None:
        # 改善量 0.2 に対して min-gain 0.3 は満たせない。
        code, out, _ = self.judge_case(WIN_BEFORE, WIN_AFTER, "win_rate", min_gain="0.3")
        self.assertEqual(code, 1)
        self.assertEqual(json.loads(out)["decision"], "reject")

    def test_no_change_is_rejected_even_with_zero_min_gain(self) -> None:
        code, out, _ = self.judge_case(WIN_BEFORE, WIN_BEFORE, "win_rate", min_gain="0")
        self.assertEqual(code, 1)
        self.assertEqual(json.loads(out)["decision"], "reject")

    def test_too_few_games_is_undetermined(self) -> None:
        # after が 5 局しか無いため、min-games 10 を満たさない。
        code, out, _ = self.judge_case(WIN_BEFORE, WIN_AFTER[:5], "win_rate")
        self.assertEqual(code, 2)
        data = json.loads(out)
        self.assertEqual(data["decision"], "undetermined")
        self.assertIn("局数", data["reason"])

    def test_missing_metric_is_error(self) -> None:
        b = write_case(self.root / "before", WIN_BEFORE)
        a = write_case(self.root / "after", WIN_AFTER)
        code, _, err = run_cli(
            ["--before", str(b), "--after", str(a), "--min-gain", "0.1", "--min-games", "10"]
        )
        self.assertEqual(code, 2)
        self.assertIn("--metric", err)

    def test_unknown_metric_is_error(self) -> None:
        code, _, _ = self.judge_case(WIN_BEFORE, WIN_AFTER, "draw_rate")
        self.assertEqual(code, 2)

    def test_time_forfeit_rate_decrease_is_adopted(self) -> None:
        code, out, _ = self.judge_case(TF_BEFORE, TF_AFTER, "time_forfeit_rate")
        self.assertEqual(code, 0)
        data = json.loads(out)
        self.assertEqual(data["decision"], "adopt")
        self.assertAlmostEqual(data["before_value"], 0.3)
        self.assertAlmostEqual(data["after_value"], 0.1)
        self.assertAlmostEqual(data["gain"], 0.2)

    def test_time_forfeit_rate_increase_is_rejected(self) -> None:
        code, out, _ = self.judge_case(TF_AFTER, TF_BEFORE, "time_forfeit_rate")
        self.assertEqual(code, 1)
        self.assertEqual(json.loads(out)["decision"], "reject")

    def test_other_metric_worsening_does_not_change_decision(self) -> None:
        # win_rate は 0.4 → 0.6 で改善、time_forfeit_rate は 0 → 0.2 で悪化する。
        before = [("a_win", "win")] * 4 + [("b_win", "win")] * 6
        after = [("a_win", "win")] * 6 + [("b_win", "time_forfeit")] * 2 + [("b_win", "win")] * 2
        code, out, _ = self.judge_case(before, after, "win_rate")
        self.assertEqual(code, 0)
        data = json.loads(out)
        self.assertEqual(data["decision"], "adopt")
        self.assertIn("time_forfeit_rate", data["reason"])

    def test_other_metric_worsening_does_not_block_time_forfeit_adoption(self) -> None:
        # time_forfeit_rate は 0.3 → 0.1 で改善、win_rate は 0.7 → 0.5 で悪化する。
        before = [("b_win", "time_forfeit")] * 3 + [("a_win", "win")] * 7
        after = [("b_win", "time_forfeit")] * 1 + [("a_win", "win")] * 5 + [("b_win", "win")] * 4
        code, out, _ = self.judge_case(before, after, "time_forfeit_rate")
        self.assertEqual(code, 0)
        data = json.loads(out)
        self.assertEqual(data["decision"], "adopt")
        self.assertIn("win_rate", data["reason"])

    def test_negative_min_gain_is_error(self) -> None:
        code, _, _ = self.judge_case(WIN_BEFORE, WIN_AFTER, "win_rate", min_gain="-0.1")
        self.assertEqual(code, 2)

    def test_non_numeric_min_gain_is_error(self) -> None:
        code, _, _ = self.judge_case(WIN_BEFORE, WIN_AFTER, "win_rate", min_gain="abc")
        self.assertEqual(code, 2)

    def test_zero_min_games_is_error(self) -> None:
        code, _, _ = self.judge_case(WIN_BEFORE, WIN_AFTER, "win_rate", min_games="0")
        self.assertEqual(code, 2)

    def test_summary_mismatch_is_undetermined(self) -> None:
        b = write_case(self.root / "before", WIN_BEFORE)
        a = write_case(self.root / "after", WIN_AFTER)
        # summary.json の局数だけを書き換えて、games.jsonl と食い違わせる。
        data = json.loads(a.read_text(encoding="utf-8"))
        data["games"] = 11
        a.write_text(json.dumps(data), encoding="utf-8")
        code, _, err = run_cli(
            [
                "--before", str(b),
                "--after", str(a),
                "--metric", "win_rate",
                "--min-gain", "0.1",
                "--min-games", "10",
            ]
        )
        self.assertEqual(code, 2)
        self.assertIn("一致しません", err)

    def test_missing_games_file_is_undetermined(self) -> None:
        b = write_case(self.root / "before", WIN_BEFORE)
        a = write_case(self.root / "after", WIN_AFTER)
        (a.parent / "games.jsonl").unlink()
        code, _, err = run_cli(
            [
                "--before", str(b),
                "--after", str(a),
                "--metric", "win_rate",
                "--min-gain", "0.1",
                "--min-games", "10",
            ]
        )
        self.assertEqual(code, 2)
        self.assertIn("games.jsonl", err)


if __name__ == "__main__":
    unittest.main()
