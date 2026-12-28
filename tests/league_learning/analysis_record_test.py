"""analysis_record.py の記録作成・符号・失敗時の挙動を検査する unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import shlex
import sys
import tempfile
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import analysis_record  # noqa: E402
import danger_flags  # noqa: E402

# 局面の指し手の数 x 10 を返す評価コマンド（手数で値が変わるので、前後・符号を区別できる）。
EVAL_SCRIPT = (
    "import sys\n"
    "t = sys.stdin.read().split()\n"
    "n = len(t) - 3 if 'moves' in t else 0\n"
    "print(n * 10)\n"
)
# 固定値を返すコマンド。
CONST_SCRIPT = "import sys\nsys.stdin.read()\nprint(3)\n"
FAIL_SCRIPT = "import sys\nsys.stdin.read()\nsys.exit(5)\n"
TEXT_SCRIPT = "import sys\nsys.stdin.read()\nprint('abc')\n"
NAN_SCRIPT = "import sys\nsys.stdin.read()\nprint('nan')\n"


# {
#   "責務": {"AnalysisRecordTest": "analysis_record の出力・符号・エラー処理を検査する"},
#   "処理": ["一時ディレクトリに games.jsonl と外部コマンド用スクリプトを作る", "main を呼んで終了コードと出力を確認する"],
#   "フィールド": {"tmp": "テストごとの一時ディレクトリ"}
# }
class AnalysisRecordTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時ディレクトリと games.jsonl（2局）を用意する"},
    #   "処理": ["局0は開始手1つ+指し手3手、局1は開始手なし+指し手2手の games.jsonl を書く"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def setUp(self) -> None:
        self._dir = tempfile.TemporaryDirectory()
        self.addCleanup(self._dir.cleanup)
        self.tmp = Path(self._dir.name)
        rows = [
            {"game": 0, "plies": 3, "opening_moves": ["7g7f"], "moves": ["3c3d", "2g2f", "8c8d"]},
            {"game": 1, "plies": 2, "opening_moves": [], "moves": ["7g7f", "3c3d"]},
        ]
        self.games = self.tmp / "games.jsonl"
        self.games.write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")

    # {
    #   "責務": {"command": "スクリプトの内容を一時ファイルに書き、sys.executable で実行するコマンド文字列を返す"},
    #   "処理": ["スクリプトを書く", "shlex.quote で引用して連結する"],
    #   "引数": {"name": "スクリプトのファイル名", "source": "Python のソース"},
    #   "戻り値": {"command": "コマンド文字列"}
    # }
    def command(self, name: str, source: str) -> str:
        path = self.tmp / name
        path.write_text(source, encoding="utf-8")
        return f"{shlex.quote(sys.executable)} {shlex.quote(str(path))}"

    # {
    #   "責務": {"run": "main を呼び、終了コードを返す（標準エラーは捨てる）"},
    #   "処理": ["引数を組み立てる", "標準エラーを抑えて main を実行する"],
    #   "引数": {"out": "出力先", "eval_cmd": "評価コマンド", "other": "material と king safety に使うコマンド"},
    #   "戻り値": {"code": "終了コード"}
    # }
    def run_main(self, out: Path, eval_cmd: str, other: str) -> int:
        argv = [
            "--games", str(self.games), "--out", str(out), "--eval-cmd", eval_cmd,
            "--material-cmd", other, "--king-safety-cmd", other,
        ]
        with contextlib.redirect_stderr(io.StringIO()):
            return analysis_record.main(argv)

    def test_rows_sign_and_readable_by_danger_flags(self) -> None:
        out = self.tmp / "analysis.jsonl"
        code = self.run_main(out, self.command("e.py", EVAL_SCRIPT), self.command("c.py", CONST_SCRIPT))
        self.assertEqual(code, 0)
        rows = [json.loads(line) for line in out.read_text(encoding="utf-8").splitlines()]
        self.assertEqual(len(rows), 5)
        self.assertEqual([(r["game"], r["ply"]) for r in rows], [(0, 1), (0, 2), (0, 3), (1, 1), (1, 2)])
        # 局0 ply1: 局面 ply0 は手1つ（評価 10）、局面 ply1 は手2つ（評価 20 → 符号反転で -20）。
        self.assertEqual(rows[0]["eval_before_cp"], 10)
        self.assertEqual(rows[0]["eval_after_cp"], -20)
        # 局1 ply1: 手0つ→評価 0、手1つ→ -10。
        self.assertEqual((rows[3]["eval_before_cp"], rows[3]["eval_after_cp"]), (0, -10))
        self.assertEqual((rows[0]["material_loss"], rows[0]["king_safety_drop_cp"]), (3, 3))
        # danger_flags の読込関数で読めて、局・手数が games.jsonl と整合する。
        records = danger_flags.load_analysis(out)
        plies = danger_flags.load_games_plies(self.games)
        self.assertEqual({g: len(m) for g, m in records.items()}, plies)

    def test_command_failure_exits_2_without_output(self) -> None:
        out = self.tmp / "analysis.jsonl"
        ok = self.command("c.py", CONST_SCRIPT)
        for name, source in (("f.py", FAIL_SCRIPT), ("t.py", TEXT_SCRIPT), ("n.py", NAN_SCRIPT)):
            bad = self.command(name, source)
            self.assertEqual(self.run_main(out, bad, ok), 2, name)
            self.assertFalse(out.exists(), name)
        # material 側の失敗でも出力を残さない（途中まで進んだ後の失敗）。
        self.assertEqual(self.run_main(out, self.command("e.py", EVAL_SCRIPT), self.command("f2.py", FAIL_SCRIPT)), 2)
        self.assertFalse(out.exists())

    def test_existing_out_not_overwritten(self) -> None:
        out = self.tmp / "analysis.jsonl"
        out.write_text("keep\n", encoding="utf-8")
        code = self.run_main(out, self.command("e.py", EVAL_SCRIPT), self.command("c.py", CONST_SCRIPT))
        self.assertEqual(code, 2)
        self.assertEqual(out.read_text(encoding="utf-8"), "keep\n")

    def test_bad_games_exits_2(self) -> None:
        self.games.write_text('{"game": 0, "plies": 2, "moves": ["7g7f"]}\n', encoding="utf-8")
        out = self.tmp / "analysis.jsonl"
        code = self.run_main(out, self.command("e.py", EVAL_SCRIPT), self.command("c.py", CONST_SCRIPT))
        self.assertEqual(code, 2)
        self.assertFalse(out.exists())


if __name__ == "__main__":
    unittest.main()
