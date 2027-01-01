"""time_limit.py の時間上限の読み取りと打ち切りを検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/learning_core を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "learning_core"))

import time_limit  # noqa: E402


# {
#   "責務": {"TimeLimitTest": "時間上限の読み取り・既定値・超過時の打ち切りを検査する"},
#   "処理": ["正常な値と不正な値の parse を調べる", "環境変数の未設定と設定を調べる", "超過と正常終了を実際のプロセスで調べる"],
#   "副作用": {"プロセス": "sys.executable を短く起動する"}
# }
class TimeLimitTest(unittest.TestCase):
    # {
    #   "責務": {"test_parse_accepts_positive_numbers": "正の数の文字列を秒数に変換できることを確かめる"},
    #   "処理": ["600 と 90.5 を parse する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_parse_accepts_positive_numbers(self) -> None:
        self.assertEqual(time_limit.parse_time_limit("600"), 600.0)
        self.assertEqual(time_limit.parse_time_limit("90.5"), 90.5)

    # {
    #   "責務": {"test_parse_rejects_invalid": "数値でない・0 以下・有限でない値を拒否することを確かめる"},
    #   "処理": ["abc、0、-1、nan、inf を parse し ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_parse_rejects_invalid(self) -> None:
        for text in ("abc", "0", "-1", "nan", "inf"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                time_limit.parse_time_limit(text)

    # {
    #   "責務": {"test_environ_default_and_override": "環境変数が無ければ既定値、あれば設定値を使うことを確かめる"},
    #   "処理": ["空の辞書で既定値を得る", "設定値 120 で 120.0 を得る", "不正値で ValueError を得る"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_environ_default_and_override(self) -> None:
        self.assertEqual(time_limit.time_limit_from_environ({}), time_limit.DEFAULT_TIME_LIMIT_SEC)
        env = {time_limit.TIME_LIMIT_ENV: "120"}
        self.assertEqual(time_limit.time_limit_from_environ(env), 120.0)
        with self.assertRaises(ValueError):
            time_limit.time_limit_from_environ({time_limit.TIME_LIMIT_ENV: "-5"})

    # {
    #   "責務": {"test_run_completes_within_limit": "上限内に終わるコマンドは終了コードを返すことを確かめる"},
    #   "処理": ["exit 3 のコマンドを 30 秒上限で実行する", "exit_code が 3、timed_out が偽であることを期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_run_completes_within_limit(self) -> None:
        result = time_limit.run_with_time_limit(
            [sys.executable, "-c", "import sys; sys.exit(3)"], 30.0
        )
        self.assertEqual(result["exit_code"], 3)
        self.assertFalse(result["timed_out"])

    # {
    #   "責務": {"test_run_stops_on_timeout": "上限を超えたコマンドが打ち切られることを確かめる"},
    #   "処理": ["長く眠るコマンドを 0.5 秒上限で実行する", "timed_out が真、exit_code が None であることを期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_run_stops_on_timeout(self) -> None:
        result = time_limit.run_with_time_limit(
            [sys.executable, "-c", "import time; time.sleep(60)"], 0.5
        )
        self.assertTrue(result["timed_out"])
        self.assertIsNone(result["exit_code"])

    # {
    #   "責務": {"test_run_rejects_bad_cmd": "空のコマンドや空文字を含むコマンドを拒否することを確かめる"},
    #   "処理": ["空の配列と空文字を含む配列で ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_run_rejects_bad_cmd(self) -> None:
        with self.assertRaises(ValueError):
            time_limit.run_with_time_limit([], 10.0)
        with self.assertRaises(ValueError):
            time_limit.run_with_time_limit(["", "x"], 10.0)


if __name__ == "__main__":
    unittest.main()
