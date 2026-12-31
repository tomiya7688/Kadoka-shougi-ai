#!/usr/bin/env python3
# {
#   "責務": "固定 fixture の検査が、追加を通し、変更・削除・改名・不正な基点を拒否することを確かめる",
#   "処理": "一時 git リポジトリに commit を作り、検査スクリプトの終了コードを比べる"
# }
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "tools" / "check_wire_fixtures.py"


# {
#   "責務": "一時リポジトリで固定 fixture の検査を試す"
# }
class WireFixturesCheckTest(unittest.TestCase):
    # {
    #   "責務": "fixture を1件持つ基点 commit を作る"
    # }
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.env = dict(os.environ, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
        for key in ("GIT_AUTHOR_NAME", "GIT_COMMITTER_NAME", "GIT_AUTHOR_EMAIL", "GIT_COMMITTER_EMAIL"):
            self.env[key] = "test"
        self.fixtures = self.root / "tests" / "fixtures" / "wire_v1"
        self.fixtures.mkdir(parents=True)
        (self.fixtures / "a.json").write_text('{"version":1}\n', encoding="utf-8")
        self.git("init", "-q")
        self.commit()
        self.git("branch", "base")

    # {
    #   "責務": "一時リポジトリを削除する"
    # }
    def tearDown(self) -> None:
        self.temp.cleanup()

    # {
    #   "責務": "一時リポジトリで git を実行する",
    #   "引数": {"args": "git の引数"}
    # }
    def git(self, *args: str) -> None:
        subprocess.run(["git", *args], cwd=self.root, env=self.env, check=True, capture_output=True)

    # {
    #   "責務": "作業内容をすべて commit する"
    # }
    def commit(self) -> None:
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "change")

    # {
    #   "責務": "検査スクリプトを実行する",
    #   "引数": {"base": "比較の基点"},
    #   "戻り値": "終了コード"
    # }
    def check(self, base: str = "base") -> int:
        command = [sys.executable, str(SCRIPT), "--base", base, "--head", "HEAD"]
        return subprocess.run(command, cwd=self.root, env=self.env, capture_output=True).returncode

    # {
    #   "責務": "追加は通ることを確かめる"
    # }
    def test_addition_is_allowed(self) -> None:
        (self.fixtures / "b.json").write_text("{}\n", encoding="utf-8")
        self.commit()
        self.assertEqual(self.check(), 0)

    # {
    #   "責務": "内容の変更を拒否することを確かめる"
    # }
    def test_modification_is_rejected(self) -> None:
        (self.fixtures / "a.json").write_text('{"version":2}\n', encoding="utf-8")
        self.commit()
        self.assertEqual(self.check(), 1)

    # {
    #   "責務": "削除を拒否することを確かめる"
    # }
    def test_deletion_is_rejected(self) -> None:
        (self.fixtures / "a.json").unlink()
        self.commit()
        self.assertEqual(self.check(), 1)

    # {
    #   "責務": "改名を拒否することを確かめる"
    # }
    def test_rename_is_rejected(self) -> None:
        (self.fixtures / "a.json").rename(self.fixtures / "c.json")
        self.commit()
        self.assertEqual(self.check(), 1)

    # {
    #   "責務": "存在しない基点を失敗として扱うことを確かめる"
    # }
    def test_unknown_base_fails(self) -> None:
        self.assertEqual(self.check("missing"), 2)


if __name__ == "__main__":
    unittest.main()
