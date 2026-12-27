"""tools/parallel_slots/candidates.py の候補除外・台帳の異常・終了コードを検査する unittest。

実行: python3 -I -m unittest discover -s tools -p 'test_parallel*.py'
"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/parallel_slots を import できるようにする。
sys.path.insert(0, str(Path(__file__).resolve().parent / "parallel_slots"))

import candidates  # noqa: E402

ISSUES = "101\t実装A\n102\t実装B\n103\t実装C\n104\t実装D\n105\t実装E\n106\t実装F\n"


# {
#   "責務": {"write_text": "検査用の一時ファイルに文字列を書く"},
#   "処理": ["ディレクトリ直下に指定名でファイルを作る", "UTF-8 で書いてパスを返す"],
#   "引数": {"directory": "一時ディレクトリのパス", "name": "ファイル名", "text": "書く内容"},
#   "戻り値": {"path": "作ったファイルのパス"},
#   "副作用": {"file": "一時ディレクトリにファイルを作る"}
# }
def write_text(directory: str, name: str, text: str) -> Path:
    path = Path(directory) / name
    path.write_text(text, encoding="utf-8")
    return path


# {
#   "責務": {"ledger_with": "state の異なる担当の行を含む台帳の JSON 文字列を作る"},
#   "処理": ["running・done・partial・none・failed の行を並べる", "issue は文字列で書く"],
#   "戻り値": {"text": "台帳 JSON の文字列"}
# }
def ledger_with_states() -> str:
    agents = [
        {"id": "a-101", "issue": "101", "worktree": "/w/101", "state": "running", "started": 1},
        {"id": "a-102", "issue": "102", "worktree": "/w/102", "state": "done", "started": 1},
        {"id": "a-103", "issue": "103", "worktree": "/w/103", "state": "partial", "started": 1},
        {"id": "a-104", "issue": "104", "worktree": "/w/104", "state": "none", "started": 1},
        # guard は failed を書かないが、上記以外の state は除外しないことを確かめる
        {"id": "a-105", "issue": "105", "worktree": "/w/105", "state": "failed", "started": 1},
        # 番号に # が付いていても同じ Issue として扱う
        {"id": "a-106", "issue": "#106", "worktree": "/w/106", "state": "running", "started": 1},
    ]
    return json.dumps({"agents": agents, "hold": {}}, ensure_ascii=False)


class CandidatesTest(unittest.TestCase):
    # {
    #   "責務": {"CandidatesTest": "候補の除外（running のみ）と残す state、台帳の異常、終了コードを検査する"},
    #   "処理": ["一時ディレクトリに台帳と Issue 一覧を書く", "candidates と main の結果を比べる"],
    #   "補足": ["台帳の形は agents の list を持つ JSON とする", "open PR の有無は入力に無いため、PR を持つ Issue も running でなければ候補に残る"]
    # }

    def setUp(self) -> None:
        # 各試験で一時ディレクトリを作り、後始末を登録する
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.issues = str(write_text(self.dir, "issues.tsv", ISSUES))

    def test_running_is_excluded(self) -> None:
        # running（101・106）の Issue だけが候補から外れ、done（102）は残る
        ledger = write_text(self.dir, "parallel_slots.json", ledger_with_states())
        numbers = [n for n, _ in candidates.candidates(str(ledger), self.issues)]
        self.assertEqual(numbers, ["102", "103", "104", "105"])

    def test_partial_none_and_other_states_remain(self) -> None:
        # done・partial・none・failed は除外せず、候補に残す（PR を持つ Issue も同様）
        ledger = write_text(self.dir, "parallel_slots.json", ledger_with_states())
        numbers = [n for n, _ in candidates.candidates(str(ledger), self.issues)]
        for remain in ("102", "103", "104", "105"):
            self.assertIn(remain, numbers)

    def test_missing_ledger_excludes_nothing(self) -> None:
        # 台帳が無い時は担当が無いので、全件が候補になる
        missing = str(Path(self.dir) / "none.json")
        numbers = [n for n, _ in candidates.candidates(missing, self.issues)]
        self.assertEqual(numbers, ["101", "102", "103", "104", "105", "106"])

    def test_broken_json_raises_ledger_error(self) -> None:
        # 壊れた台帳では候補を出さず、LedgerError を投げる
        ledger = write_text(self.dir, "parallel_slots.json", "{ 壊れ")
        with self.assertRaises(candidates.LedgerError):
            candidates.candidates(str(ledger), self.issues)

    def test_agents_not_list_raises_ledger_error(self) -> None:
        # agents が list でない台帳は形が違うので拒否する
        ledger = write_text(self.dir, "parallel_slots.json", json.dumps({"agents": {}}))
        with self.assertRaises(candidates.LedgerError):
            candidates.running_issues(str(ledger))

    def test_main_too_few_arguments_returns_2(self) -> None:
        # 引数が足りない時は使い方を出して終了コード 2
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = candidates.main(["candidates.py", "only-one"])
        self.assertEqual(code, 2)
        self.assertIn("使い方", out.getvalue())

    def test_main_no_arguments_returns_2(self) -> None:
        # 引数が無い時も終了コード 2
        with contextlib.redirect_stdout(io.StringIO()):
            code = candidates.main(["candidates.py"])
        self.assertEqual(code, 2)

    def test_main_prints_candidates_and_returns_0(self) -> None:
        # 正常な時は候補を番号とタイトルのタブ区切りで出し、0 を返す
        ledger = write_text(self.dir, "parallel_slots.json", ledger_with_states())
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = candidates.main(["candidates.py", str(ledger), self.issues])
        self.assertEqual(code, 0)
        self.assertEqual(out.getvalue().splitlines()[0], "102\t実装B")
        self.assertEqual(len(out.getvalue().splitlines()), 4)

    def test_main_broken_ledger_returns_1(self) -> None:
        # 台帳の異常は理由を出し、終了コード 1 を返す（候補は出さない）
        ledger = write_text(self.dir, "parallel_slots.json", "{ 壊れ")
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = candidates.main(["candidates.py", str(ledger), self.issues])
        self.assertEqual(code, 1)
        self.assertIn("台帳の異常", out.getvalue())


if __name__ == "__main__":
    unittest.main()
