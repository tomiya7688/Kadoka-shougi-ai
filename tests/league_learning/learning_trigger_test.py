"""learning_trigger.py の判定と CLI を検査する unittest。"""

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

import learning_trigger  # noqa: E402


# {
#   "責務": {"run_cli": "CLI を引数で実行し、終了コードと標準出力・標準エラーを返す"},
#   "処理": ["main を呼び、標準出力と標準エラーを捕まえる"],
#   "引数": {"argv": "main に渡す引数の配列"},
#   "戻り値": {"code": "終了コード", "out": "標準出力", "err": "標準エラー"},
#   "副作用": {}
# }
def run_cli(argv: list[str]) -> tuple[int, str, str]:
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = learning_trigger.main(argv)
    return code, out.getvalue(), err.getvalue()


class ShouldTriggerTest(unittest.TestCase):
    def test_per_game_triggers_when_count_increases(self) -> None:
        result = learning_trigger.should_trigger(11, 10, "per_game")
        self.assertTrue(result["trigger"])
        self.assertIsInstance(result["reason"], str)
        self.assertTrue(result["reason"])

    def test_per_game_does_not_trigger_without_increase(self) -> None:
        result = learning_trigger.should_trigger(10, 10, "per_game")
        self.assertFalse(result["trigger"])

    def test_every_n_below_n_does_not_trigger(self) -> None:
        self.assertFalse(learning_trigger.should_trigger(14, 10, "every_n", 5)["trigger"])

    def test_every_n_exactly_n_triggers(self) -> None:
        self.assertTrue(learning_trigger.should_trigger(15, 10, "every_n", 5)["trigger"])

    def test_every_n_over_n_triggers(self) -> None:
        self.assertTrue(learning_trigger.should_trigger(17, 10, "every_n", 5)["trigger"])

    def test_every_n_missing_n_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger(15, 10, "every_n")

    def test_every_n_zero_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger(15, 10, "every_n", 0)

    def test_every_n_negative_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger(15, 10, "every_n", -1)

    def test_every_n_float_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger(15, 10, "every_n", 2.5)

    def test_every_n_bool_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger(15, 10, "every_n", True)

    def test_unknown_policy_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger(15, 10, "hourly", 5)

    def test_decreasing_total_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger(9, 10, "per_game")

    def test_non_int_total_raises(self) -> None:
        with self.assertRaises(ValueError):
            learning_trigger.should_trigger("11", 10, "per_game")


class CliTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.folder = Path(self._tmp.name)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def write_state(self, content: object) -> Path:
        path = self.folder / "state.json"
        if isinstance(content, str):
            path.write_text(content, encoding="utf-8")
        else:
            path.write_text(json.dumps(content), encoding="utf-8")
        return path

    def test_trigger_exit_0_and_json(self) -> None:
        path = self.write_state({"finished_games_total": 15, "last_trigger_total": 10})
        code, out, _ = run_cli(["--state", str(path), "--policy", "every_n", "--every-n", "5"])
        self.assertEqual(code, 0)
        payload = json.loads(out)
        self.assertTrue(payload["trigger"])
        self.assertIsInstance(payload["reason"], str)

    def test_no_trigger_exit_1_and_json(self) -> None:
        path = self.write_state({"finished_games_total": 12, "last_trigger_total": 10})
        code, out, _ = run_cli(["--state", str(path), "--policy", "every_n", "--every-n", "5"])
        self.assertEqual(code, 1)
        self.assertFalse(json.loads(out)["trigger"])

    def test_per_game_cli(self) -> None:
        path = self.write_state({"finished_games_total": 11, "last_trigger_total": 10})
        code, out, _ = run_cli(["--state", str(path), "--policy", "per_game"])
        self.assertEqual(code, 0)
        self.assertTrue(json.loads(out)["trigger"])

    def test_every_n_without_n_is_exit_2(self) -> None:
        path = self.write_state({"finished_games_total": 15, "last_trigger_total": 10})
        code, out, err = run_cli(["--state", str(path), "--policy", "every_n"])
        self.assertEqual(code, 2)
        self.assertEqual(out, "")
        self.assertTrue(err)

    def test_every_n_zero_is_exit_2(self) -> None:
        path = self.write_state({"finished_games_total": 15, "last_trigger_total": 10})
        code, _, err = run_cli(["--state", str(path), "--policy", "every_n", "--every-n", "0"])
        self.assertEqual(code, 2)
        self.assertTrue(err)

    def test_every_n_not_integer_is_exit_2(self) -> None:
        path = self.write_state({"finished_games_total": 15, "last_trigger_total": 10})
        code, _, _ = run_cli(["--state", str(path), "--policy", "every_n", "--every-n", "2.5"])
        self.assertEqual(code, 2)

    def test_every_n_given_for_per_game_is_exit_2(self) -> None:
        path = self.write_state({"finished_games_total": 15, "last_trigger_total": 10})
        code, _, _ = run_cli(["--state", str(path), "--policy", "per_game", "--every-n", "5"])
        self.assertEqual(code, 2)

    def test_missing_state_key_is_exit_2(self) -> None:
        path = self.write_state({"finished_games_total": 15})
        code, out, err = run_cli(["--state", str(path), "--policy", "per_game"])
        self.assertEqual(code, 2)
        self.assertEqual(out, "")
        self.assertIn("last_trigger_total", err)

    def test_non_integer_state_value_is_exit_2(self) -> None:
        path = self.write_state({"finished_games_total": "15", "last_trigger_total": 10})
        code, _, _ = run_cli(["--state", str(path), "--policy", "per_game"])
        self.assertEqual(code, 2)

    def test_broken_json_state_is_exit_2(self) -> None:
        path = self.write_state("{not json")
        code, _, _ = run_cli(["--state", str(path), "--policy", "per_game"])
        self.assertEqual(code, 2)

    def test_missing_state_file_is_exit_2(self) -> None:
        path = self.folder / "absent.json"
        code, _, _ = run_cli(["--state", str(path), "--policy", "per_game"])
        self.assertEqual(code, 2)


if __name__ == "__main__":
    unittest.main()
