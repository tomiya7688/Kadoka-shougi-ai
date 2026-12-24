"""usi_eval_cmd.py の評価と CLI を検査する unittest。

実際の USI エンジンは使わず、Python で作った偽のエンジンを --engine に渡します。
"""

from __future__ import annotations

import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import usi_eval_cmd  # noqa: E402

# 偽のエンジンの雛形。__NAME__ の部分を、テストごとの値に置き換えて使う。
#   LOG: 受けた行を書き出すファイル、INFO: go に返す行の配列、USIOK・READYOK: 応答するか、QUIT_HANG: quit を無視して眠るか。
FAKE_ENGINE = """
import sys
import time

LOG = __LOG__
INFO = __INFO__
USIOK = __USIOK__
READYOK = __READYOK__
QUIT_HANG = __QUIT_HANG__


def out(line):
    print(line, flush=True)


def log(line):
    with open(LOG, "a", encoding="utf-8") as f:
        f.write(line + "\\n")


while True:
    raw = sys.stdin.readline()
    if not raw:
        break
    line = raw.strip()
    log(line)
    if line == "usi":
        out("id name fake")
        if USIOK:
            out("usiok")
    elif line == "isready":
        if READYOK:
            out("readyok")
    elif line.startswith("go depth"):
        for info in INFO:
            out(info)
        out("bestmove 7g7f")
    elif line == "quit":
        if QUIT_HANG:
            time.sleep(60)
        break
"""


# {
#   "責務": {"run_cli": "CLI を実行し、終了コードと標準出力・標準エラーを返す"},
#   "処理": ["標準入力を差し替える", "標準出力と標準エラーを捕捉する", "argparse の終了(SystemExit)を終了コードへ変換する"],
#   "引数": {"argv": "CLI へ渡す引数", "stdin_text": "標準入力の内容"},
#   "戻り値": {"result": "(終了コード, 標準出力, 標準エラー)"}
# }
def run_cli(argv: list[str], stdin_text: str) -> tuple[int, str, str]:
    out = io.StringIO()
    err = io.StringIO()
    with mock.patch("sys.stdin", io.StringIO(stdin_text)), contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            code = usi_eval_cmd.main(argv)
        except SystemExit as exit_error:
            code = exit_error.code
    return code, out.getvalue(), err.getvalue()


class UsiEvalCmdTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "テスト用の一時フォルダを作る"},
    #   "処理": ["一時フォルダを作る", "偽のエンジンと行ログの置き場にする"],
    #   "副作用": {"一時フォルダ": "作成する（tearDown で削除する）"}
    # }
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    # {
    #   "責務": {"tearDown": "一時フォルダを削除する"},
    #   "処理": ["一時フォルダを削除する"],
    #   "副作用": {"一時フォルダ": "削除する"}
    # }
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {
    #   "責務": {"engine": "偽のエンジンの実行ファイルを作り、そのパスを返す"},
    #   "処理": ["FAKE_ENGINE の __NAME__ を値に置き換えてスクリプトを書く", "sys.executable を指す shebang を付けて実行権限を与える"],
    #   "引数": {"name": "ファイル名", "info": "go に返す info 行の配列", "usiok": "usiok を返すか", "readyok": "readyok を返すか", "quit_hang": "quit を無視して眠るか"},
    #   "戻り値": {"path": "実行ファイルのパス（文字列）"},
    #   "副作用": {"一時フォルダ": "スクリプトを書く"}
    # }
    def engine(self, name: str, info: list[str], usiok: bool = True, readyok: bool = True, quit_hang: bool = False) -> str:
        log = self.tmp / (name + ".log")
        source = (
            FAKE_ENGINE.replace("__LOG__", repr(str(log)))
            .replace("__INFO__", repr(info))
            .replace("__USIOK__", repr(usiok))
            .replace("__READYOK__", repr(readyok))
            .replace("__QUIT_HANG__", repr(quit_hang))
        )
        path = self.tmp / name
        path.write_text(f"#!{sys.executable}\n" + source, encoding="utf-8")
        path.chmod(0o755)
        return str(path)

    # {
    #   "責務": {"engine_log": "偽のエンジンが受けた行を読む"},
    #   "処理": ["ログファイルを読み、行の配列にする（無ければ空）"],
    #   "引数": {"name": "偽のエンジンのファイル名"},
    #   "戻り値": {"lines": "受けた行の配列"}
    # }
    def engine_log(self, name: str) -> list[str]:
        path = self.tmp / (name + ".log")
        if not path.exists():
            return []
        return path.read_text(encoding="utf-8").splitlines()

    # {
    #   "責務": {"args": "必須の引数をまとめて作る"},
    #   "処理": ["--engine・--depth・--timeout-sec を並べる", "追加の引数を末尾に付ける"],
    #   "引数": {"engine": "エンジンのパス", "extra": "追加の引数の配列", "timeout": "--timeout-sec の値"},
    #   "戻り値": {"argv": "CLI の引数の配列"}
    # }
    def args(self, engine: str, extra: list[str] | None = None, timeout: str = "5", depth: str = "3") -> list[str]:
        return ["--engine", engine, "--depth", depth, "--timeout-sec", timeout] + (extra or [])

    def test_normal_response_prints_cp(self) -> None:
        engine = self.engine("ok", ["info depth 1 score cp 12 pv 7g7f", "info depth 2 score cp -34 pv 7g7f"])
        code, out, err = run_cli(self.args(engine), "position startpos moves 7g7f 3c3d\n")
        self.assertEqual((code, out), (0, "-34\n"), err)

    def test_last_scored_info_is_used_and_trailing_info_without_score_is_ignored(self) -> None:
        engine = self.engine("trail", ["info depth 1 score cp 5", "info nps 100 hashfull 3"])
        code, out, _ = run_cli(self.args(engine), "position startpos\n")
        self.assertEqual((code, out), (0, "5\n"))

    def test_score_mate_exits_2(self) -> None:
        engine = self.engine("mate", ["info depth 3 score mate 5"])
        code, out, err = run_cli(self.args(engine), "position startpos\n")
        self.assertEqual(code, 2)
        self.assertEqual(out, "")
        self.assertIn("mate", err)

    def test_info_without_score_cp_exits_2(self) -> None:
        engine = self.engine("noscore", ["info depth 1 nps 100"])
        code, out, err = run_cli(self.args(engine), "position startpos\n")
        self.assertEqual(code, 2)
        self.assertEqual(out, "")
        self.assertIn("score", err)

    def test_silent_engine_times_out_with_exit_2(self) -> None:
        engine = self.engine("silent", [], usiok=False)
        code, out, err = run_cli(self.args(engine, timeout="0.5"), "position startpos\n")
        self.assertEqual(code, 2)
        self.assertEqual(out, "")
        self.assertIn("タイムアウト", err)

    def test_no_readyok_times_out_with_exit_2(self) -> None:
        engine = self.engine("noready", ["info depth 1 score cp 1"], readyok=False)
        code, _, _ = run_cli(self.args(engine, timeout="0.5"), "position startpos\n")
        self.assertEqual(code, 2)

    def test_engine_ignoring_quit_is_killed_and_exits_2(self) -> None:
        engine = self.engine("hang", ["info depth 1 score cp 1"], quit_hang=True)
        code, out, err = run_cli(self.args(engine, timeout="1"), "position startpos\n")
        self.assertEqual(code, 2)
        self.assertEqual(out, "")
        self.assertIn("quit", err)

    def test_missing_engine_exits_2(self) -> None:
        code, out, err = run_cli(self.args(str(self.tmp / "no-such-engine")), "position startpos\n")
        self.assertEqual((code, out), (2, ""))
        self.assertIn("起動できません", err)

    def test_invalid_position_input_exits_2(self) -> None:
        engine = self.engine("pos", ["info depth 1 score cp 1"])
        for stdin_text in ("", "\n", "position startpos\nposition startpos\n", "position startpos\n\n", "startpos\n"):
            code, out, _ = run_cli(self.args(engine), stdin_text)
            self.assertEqual((code, out), (2, ""), repr(stdin_text))

    def test_depth_zero_or_negative_exits_2(self) -> None:
        engine = self.engine("depth", ["info depth 1 score cp 1"])
        for depth in ("0", "-1", "abc"):
            code, out, _ = run_cli(self.args(engine, depth=depth), "position startpos\n")
            self.assertEqual((code, out), (2, ""), depth)

    def test_timeout_must_be_positive(self) -> None:
        engine = self.engine("tmo", ["info depth 1 score cp 1"])
        for timeout in ("0", "-2", "nan"):
            code, out, _ = run_cli(self.args(engine, timeout=timeout), "position startpos\n")
            self.assertEqual((code, out), (2, ""), timeout)

    def test_engine_option_is_sent_as_setoption_in_order(self) -> None:
        engine = self.engine("opt", ["info depth 1 score cp 7"])
        extra = ["--engine-option", "EvalFile=/x/y.bin", "--engine-option", "Threads=2"]
        code, out, err = run_cli(self.args(engine, extra), "position startpos moves 7g7f\n")
        self.assertEqual((code, out), (0, "7\n"), err)
        lines = self.engine_log("opt")
        self.assertIn("setoption name EvalFile value /x/y.bin", lines)
        self.assertIn("setoption name Threads value 2", lines)
        self.assertLess(lines.index("setoption name EvalFile value /x/y.bin"), lines.index("isready"))
        self.assertLess(lines.index("setoption name Threads value 2"), lines.index("isready"))
        self.assertIn("position startpos moves 7g7f", lines)
        self.assertIn("go depth 3", lines)

    def test_no_engine_option_sends_no_setoption(self) -> None:
        engine = self.engine("noopt", ["info depth 1 score cp 1"])
        code, _, _ = run_cli(self.args(engine), "position startpos\n")
        self.assertEqual(code, 0)
        self.assertFalse(any(line.startswith("setoption") for line in self.engine_log("noopt")))

    def test_malformed_engine_option_exits_2(self) -> None:
        engine = self.engine("badopt", ["info depth 1 score cp 1"])
        for option in ("EvalFile", "=1", "Eval File=1"):
            code, out, _ = run_cli(self.args(engine, ["--engine-option", option]), "position startpos\n")
            self.assertEqual((code, out), (2, ""), option)

    def test_score_cp_from_lines_uses_last_scored_info(self) -> None:
        lines = ["info depth 1 score cp 1", "info depth 2 score cp 9 pv 7g7f", "bestmove 7g7f"]
        self.assertEqual(usi_eval_cmd.score_cp_from_lines(lines), 9)
        with self.assertRaises(usi_eval_cmd.UsiEvalError):
            usi_eval_cmd.score_cp_from_lines(["info string score cp 3", "bestmove 7g7f"])


if __name__ == "__main__":
    unittest.main()
