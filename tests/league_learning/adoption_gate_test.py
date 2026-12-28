"""adoption_gate.py の判定と CLI を検査する unittest。"""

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


# 危険手率のテストで使う局結果（10局）と、各局の手数（4手）。
DANGER_RESULTS = [("a_win", "win")] * 5 + [("b_win", "win")] * 5
DANGER_PLIES = [4] * 10


# {
#   "責務": {"write_case_with_plies": "game・plies を持つ games.jsonl と summary.json を、フォルダに書き出す"},
#   "処理": ["局の結果に game 番号と plies を付けて games.jsonl を1局1行で書く", "summary.json を書く"],
#   "引数": {"folder": "書き出し先フォルダ", "games": "(result, reason) の配列", "plies": "局ごとの手数の配列"},
#   "戻り値": {"summary_path": "書き出した summary.json のパス"},
#   "副作用": {"folder": "summary.json と games.jsonl を作る"}
# }
def write_case_with_plies(folder: Path, games: list[tuple[str, str]], plies: list[int]) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    with open(folder / "games.jsonl", "w", encoding="utf-8") as f:
        for i, ((r, reason), p) in enumerate(zip(games, plies)):
            row = {"game": i, "result": r, "reason": reason, "plies": p}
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
#   "責務": {"flags_games": "総数 total_true 個の true を先頭から並べた危険判定の games 配列を作る"},
#   "処理": ["局ごとに plies 個の真偽値を作る", "先頭から total_true 個だけ true にする"],
#   "引数": {"total_true": "true にする手の総数", "count": "局数", "plies": "局ごとの手数"},
#   "戻り値": {"games": "game と flags を持つ辞書の配列"},
#   "エラー": {}
# }
def flags_games(total_true: int, count: int = 10, plies: int = 4) -> list[dict]:
    return [
        {"game": i, "flags": [(i * plies + p) < total_true for p in range(plies)]}
        for i in range(count)
    ]


class DangerousMoveRateTest(unittest.TestCase):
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
    #   "責務": {"run_danger": "学習前後の対局と危険判定ファイルを書き出し、CLI を実行する"},
    #   "処理": ["対局フォルダを作る", "危険判定ファイルを書く（文字列ならそのまま書く）", "指定された引数だけで CLI を実行する"],
    #   "引数": {"before_flags": "学習前の危険判定（配列、または書き出す生の文字列）", "after_flags": "学習後の危険判定（同上）", "plies": "局ごとの手数", "metric": "指標名", "min_gain": "min-gain の文字列", "with_flags": "危険判定ファイルを渡すか"},
    #   "戻り値": {"result": "(終了コード, 標準出力, 標準エラー)"}
    # }
    def run_danger(self, before_flags, after_flags, plies=None, metric="dangerous_move_rate", min_gain="0.05", with_flags=True):
        plies = plies if plies is not None else DANGER_PLIES
        b = write_case_with_plies(self.root / "before", DANGER_RESULTS, plies)
        a = write_case_with_plies(self.root / "after", DANGER_RESULTS, plies)
        argv = ["--before", str(b), "--after", str(a), "--metric", metric, "--min-gain", min_gain, "--min-games", "10"]
        if with_flags:
            paths = []
            for name, flags in (("before_flags.json", before_flags), ("after_flags.json", after_flags)):
                path = self.root / name
                text = flags if isinstance(flags, str) else json.dumps({"games": flags})
                path.write_text(text, encoding="utf-8")
                paths.append(path)
            argv += ["--danger-flags-before", str(paths[0]), "--danger-flags-after", str(paths[1])]
        return run_cli(argv)

    def test_dangerous_move_rate_decrease_is_adopted(self) -> None:
        # 危険手率は 8/40 = 0.2 から 4/40 = 0.1 へ下がるので、改善量 0.1 で採用する。
        code, out, _ = self.run_danger(flags_games(8), flags_games(4))
        self.assertEqual(code, 0)
        data = json.loads(out)
        self.assertEqual(set(data), RESULT_KEYS)
        self.assertEqual(data["decision"], "adopt")
        self.assertEqual(data["metric"], "dangerous_move_rate")
        self.assertAlmostEqual(data["before_value"], 0.2)
        self.assertAlmostEqual(data["after_value"], 0.1)
        self.assertAlmostEqual(data["gain"], 0.1)
        self.assertEqual(data["games_before"], 10)
        self.assertEqual(data["games_after"], 10)

    def test_dangerous_move_rate_increase_is_rejected(self) -> None:
        code, out, _ = self.run_danger(flags_games(4), flags_games(8))
        self.assertEqual(code, 1)
        self.assertEqual(json.loads(out)["decision"], "reject")

    def test_dangerous_move_rate_gain_below_min_gain_is_rejected(self) -> None:
        # 改善量 0.1 に対して min-gain 0.2 は満たせない。
        code, out, _ = self.run_danger(flags_games(8), flags_games(4), min_gain="0.2")
        self.assertEqual(code, 1)
        self.assertEqual(json.loads(out)["decision"], "reject")

    def test_missing_danger_flags_is_error(self) -> None:
        code, _, err = self.run_danger(flags_games(8), flags_games(4), with_flags=False)
        self.assertEqual(code, 2)
        self.assertIn("--danger-flags-before", err)

    def test_danger_flags_with_win_rate_is_error(self) -> None:
        code, _, err = self.run_danger(flags_games(8), flags_games(4), metric="win_rate")
        self.assertEqual(code, 2)
        self.assertIn("dangerous_move_rate", err)

    def test_zero_moves_is_undetermined(self) -> None:
        # 全局の手数が 0 なので、分母が 0 になり判定しない。
        code, out, _ = self.run_danger(flags_games(0, plies=0), flags_games(0, plies=0), plies=[0] * 10)
        self.assertEqual(code, 2)
        data = json.loads(out)
        self.assertEqual(data["decision"], "undetermined")
        self.assertIsNone(data["before_value"])
        self.assertIsNone(data["gain"])

    def test_flags_length_mismatch_is_error(self) -> None:
        # game 0 の flags を 3 個にして、plies 4 と一致させない。
        flags = flags_games(8)
        flags[0]["flags"] = flags[0]["flags"][:3]
        code, _, err = self.run_danger(flags, flags_games(4))
        self.assertEqual(code, 2)
        self.assertIn("plies", err)

    def test_game_set_mismatch_is_error(self) -> None:
        # 判定ファイルに game 9 が無く、games.jsonl と局の集合が違う。
        code, _, err = self.run_danger(flags_games(8, count=9), flags_games(4))
        self.assertEqual(code, 2)
        self.assertIn("一致しません", err)

    def test_duplicate_game_number_is_error(self) -> None:
        flags = flags_games(8) + [{"game": 0, "flags": [False] * 4}]
        code, _, err = self.run_danger(flags, flags_games(4))
        self.assertEqual(code, 2)
        self.assertIn("重複", err)

    def test_broken_json_is_error(self) -> None:
        code, _, err = self.run_danger("{ not json", flags_games(4))
        self.assertEqual(code, 2)
        self.assertIn("危険判定ファイル", err)


if __name__ == "__main__":
    unittest.main()


# 勝率 4/10 → 6/10 で、時間切れ負けは 2/10 → 1/10（改善のみ）。
GUARD_BEFORE = [("a_win", "win")] * 4 + [("b_win", "win")] * 4 + [("b_win", "time_forfeit")] * 2
GUARD_AFTER_OK = [("a_win", "win")] * 6 + [("b_win", "win")] * 3 + [("b_win", "time_forfeit")] * 1
# 勝率は 6/10 に上がるが、時間切れ負けが 2/10 → 4/10 に悪化する（悪化量 0.2）。
GUARD_AFTER_BAD = [("a_win", "win")] * 6 + [("b_win", "time_forfeit")] * 4


# {
#   "責務": {"ParseGuardTest": "--guard の値（METRIC=TOLERANCE）の読み取りを検査する"},
#   "処理": ["正しい形を受け付けることを確かめる", "形・指標名・許容量の不正を拒否することを確かめる"],
#   "フィールド": {},
#   "補足": ["安全指標の許容量に既定値が無いことを、拒否の検査で確かめる"]
# }
class ParseGuardTest(unittest.TestCase):
    # {
    #   "責務": {"test_valid_guard": "正しい METRIC=TOLERANCE を指標名と Fraction に読む"},
    #   "処理": ["time_forfeit_rate=0.02 を読む"],
    #   "副作用": {},
    #   "エラー": {}
    # }
    def test_valid_guard(self) -> None:
        self.assertEqual(adoption_gate.parse_guard("time_forfeit_rate=0.02"), ("time_forfeit_rate", Fraction(1, 50)))

    # {
    #   "責務": {"test_invalid_guard_is_rejected": "形・未知の指標・負の値・非有限の値を拒否する"},
    #   "処理": ["不正な文字列ごとに ArgumentTypeError を確かめる"],
    #   "副作用": {},
    #   "エラー": {}
    # }
    def test_invalid_guard_is_rejected(self) -> None:
        for text in ["win_rate", "=0.1", "time_forfeit_rate=", "unknown=0.1", "win_rate=-0.1", "win_rate=nan", "win_rate=inf", "win_rate=abc"]:
            with self.subTest(text=text), self.assertRaises(argparse.ArgumentTypeError):
                adoption_gate.parse_guard(text)


# {
#   "責務": {"GuardJudgeTest": "安全指標の許容量が判定に効くことを、CLI の結果で検査する"},
#   "処理": ["許容量内の悪化は採用、許容量超えの悪化は不採用、目的指標と同じ指標や重複は拒否を確かめる"],
#   "フィールド": {},
#   "補足": ["テスト用の一時フォルダは各テストごとに作って削除する"]
# }
class GuardJudgeTest(unittest.TestCase):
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
    #   "責務": {"guard_case": "学習前後の局結果を書き出し、guard を付けて CLI を実行する"},
    #   "処理": ["before と after の合成データを作る", "目的指標 win_rate・min-gain 0.1・min-games 10 と guard を渡して CLI を実行する"],
    #   "引数": {"after": "学習後の局結果", "guards": "--guard の文字列の配列"},
    #   "戻り値": {"result": "(終了コード, 標準出力, 標準エラー)"}
    # }
    def guard_case(self, after, guards):
        b = write_case(self.root / "before", GUARD_BEFORE)
        a = write_case(self.root / "after", after)
        argv = ["--before", str(b), "--after", str(a), "--metric", "win_rate", "--min-gain", "0.1", "--min-games", "10"]
        for g in guards:
            argv += ["--guard", g]
        return run_cli(argv)

    def test_guard_within_tolerance_is_adopted(self) -> None:
        code, out, _ = self.guard_case(GUARD_AFTER_OK, ["time_forfeit_rate=0.02"])
        self.assertEqual(code, 0)
        data = json.loads(out)
        self.assertEqual(data["decision"], "adopt")
        self.assertTrue(data["guards"][0]["ok"])

    def test_guard_drop_beyond_tolerance_is_rejected(self) -> None:
        # 勝率は上がるが、時間切れ負けの悪化 0.2 が許容量 0.05 を超えるため不採用。
        code, out, _ = self.guard_case(GUARD_AFTER_BAD, ["time_forfeit_rate=0.05"])
        self.assertEqual(code, 1)
        data = json.loads(out)
        self.assertEqual(data["decision"], "reject")
        self.assertEqual(data["gain"], 0.2)
        self.assertFalse(data["guards"][0]["ok"])
        self.assertIn("time_forfeit_rate", data["reason"])

    def test_guard_drop_at_tolerance_is_adopted(self) -> None:
        # 悪化量と許容量が同じ 0.2 のときは、許容量の内とみなす。
        code, out, _ = self.guard_case(GUARD_AFTER_BAD, ["time_forfeit_rate=0.2"])
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(out)["decision"], "adopt")

    def test_without_guard_output_has_no_guards_key(self) -> None:
        code, out, _ = self.guard_case(GUARD_AFTER_BAD, [])
        self.assertEqual(code, 0)
        self.assertNotIn("guards", json.loads(out))

    def test_guard_on_target_metric_is_error(self) -> None:
        code, _, _ = self.guard_case(GUARD_AFTER_OK, ["win_rate=0.1"])
        self.assertEqual(code, 2)

    def test_duplicate_guard_is_error(self) -> None:
        code, _, _ = self.guard_case(GUARD_AFTER_OK, ["time_forfeit_rate=0.1", "time_forfeit_rate=0.2"])
        self.assertEqual(code, 2)

    def test_danger_guard_without_flags_is_error(self) -> None:
        code, _, _ = self.guard_case(GUARD_AFTER_OK, ["dangerous_move_rate=0.1"])
        self.assertEqual(code, 2)
