"""tools/cpp_quality.py の対象選択と失敗条件を、clang ツールに依存せず検査する。"""

from __future__ import annotations

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import cpp_quality  # noqa: E402


# {
#   "責務": {"CppQualityTest": "一時リポジトリで変更ファイルの列挙と解析対象の選択を検査する"},
#   "フィールド": {"root": "一時リポジトリのルート", "temporary": "一時ディレクトリ"}
# }
class CppQualityTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "基点タグ付きの一時リポジトリを作る"},
    #   "処理": ["リポジトリを初期化する", "基点のファイルをcommitする"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name).resolve()
        self.git("init", "-q")
        self.write("inner.hpp", "#pragma once\n")
        self.write("outer.hpp", '#include "inner.hpp"\n')
        self.write("user.cpp", '#include "outer.hpp"\n')
        self.write("other.cpp", "int other;\n")
        self.commit()
        self.git("tag", "base")

    # {
    #   "責務": {"git": "一時リポジトリでgitを実行する"},
    #   "処理": ["固定の作者名でgitを実行する"],
    #   "引数": {"args": "gitへ渡す引数"},
    #   "戻り値": []
    # }
    def git(self, *args: str) -> None:
        identity = ["-c", "user.name=test", "-c", "user.email=test@example.invalid", "-c", "commit.gpgsign=false"]
        subprocess.run(["git", "-C", str(self.root), *identity, *args], check=True, capture_output=True)

    # {
    #   "責務": {"write": "一時リポジトリにファイルを書く"},
    #   "処理": ["内容をUTF-8で書く"],
    #   "引数": {"name": "相対パス", "text": "内容"},
    #   "戻り値": []
    # }
    def write(self, name: str, text: str) -> None:
        (self.root / name).write_text(text, encoding="utf-8")

    # {
    #   "責務": {"commit": "一時リポジトリの全変更をcommitする"},
    #   "処理": ["追加する", "commitする"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def commit(self) -> None:
        self.git("add", "-A")
        self.git("commit", "-qm", "test")

    # {
    #   "責務": {"database": "指定ソースのcompile_commands相当を作る"},
    #   "処理": ["ソースごとの項目を作る"],
    #   "引数": {"names": "ソースの相対パス"},
    #   "戻り値": {"entries": "翻訳単位の一覧"}
    # }
    def database(self, *names: str) -> list[dict]:
        return [{"directory": str(self.root), "file": name} for name in names]

    # {
    #   "責務": {"test_changed_files": "commit済み・未commit・未追跡の変更を列挙し、C++以外と削除を除くことを検査する"},
    #   "処理": ["各種の変更を作る", "一覧を比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_changed_files(self) -> None:
        self.write("other.cpp", "int committed;\n")
        self.commit()
        self.write("user.cpp", "int edited;\n")
        self.write("new file.hpp", "\n")
        self.write("note.md", "\n")
        (self.root / "outer.hpp").unlink()
        self.assertEqual(cpp_quality.changed_files(self.root, "base"), ["new file.hpp", "other.cpp", "user.cpp"])

    # {
    #   "責務": {"test_header_selects_indirect_users": "ヘッダー変更が間接includeする翻訳単位を選ぶことを検査する"},
    #   "処理": ["内側のヘッダーを対象にする", "選択結果を比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_header_selects_indirect_users(self) -> None:
        result = cpp_quality.select_lint_targets(self.root, ["inner.hpp"], self.database("user.cpp", "other.cpp"))
        self.assertEqual(result, ([str(self.root / "user.cpp")], []))

    # {
    #   "責務": {"test_uncovered_files_are_reported": "翻訳単位に含まれない変更を解析漏れとして返すことを検査する"},
    #   "処理": ["未登録のソースとヘッダーを渡す", "解析漏れを比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_uncovered_files_are_reported(self) -> None:
        self.write("orphan.hpp", "\n")
        result = cpp_quality.select_lint_targets(self.root, ["orphan.hpp", "other.cpp"], self.database("user.cpp"))
        self.assertEqual(result, ([], ["orphan.hpp", "other.cpp"]))

    # {
    #   "責務": {"test_failures_exit_nonzero": "変更なしは成功、データベース欠落・基点不明・ツール欠落は失敗することを検査する"},
    #   "処理": ["各条件でmainを呼ぶ", "終了コードを比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_failures_exit_nonzero(self) -> None:
        options = ["--root", str(self.root), "--base", "base", "--build-dir", str(self.root / "none")]
        self.assertEqual(cpp_quality.main(["lint", *options]), 0)
        self.write("user.cpp", "int edited;\n")
        self.assertEqual(cpp_quality.main(["lint", *options]), 2)
        self.assertEqual(cpp_quality.main(["format-check", "--root", str(self.root), "--base", "missing"]), 2)
        self.assertEqual(cpp_quality.main(["format-check", *options, "--clang-format", "kadoka-no-such-tool"]), 2)


if __name__ == "__main__":
    unittest.main()
