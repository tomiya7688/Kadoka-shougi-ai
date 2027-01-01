#!/usr/bin/env python3
"""AIファミリー名の対応表の検査（tools/check_family_names.py）を試験する（標準ライブラリだけで動く）。

使い方: python3 tests/check_family_names_test.py
  リポジトリの実際の文書に対する検査と、一時ディレクトリに作った不正な文書に対する検査を行う。
"""

from __future__ import annotations

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "tools" / "check_family_names.py"


# {"責務":"check_family_names.py を import して試験で使えるモジュールにする","処理":["spec を作る","モジュールを実行して読み込む"],"引数":{},"戻り値":{"module":"読み込んだモジュール"}}
def load_module():
    spec = importlib.util.spec_from_file_location("check_family_names", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


CHECK = load_module()

GOOD_TABLE = """# 文書

## AIファミリー名対応表

| 識別子（family） | 英語表示 | 日本語表示 | 決め方 |
| --- | --- | --- | --- |
| `evaluate` | Evaluate | 評価 | x |
| `evaluate_learning` | Evaluate Learning | 評価と学習 | x |
| `hyper_fast` | Hyper Fast | 超高速 | x |
| `super_star` | Super Star | スーパースター | x |

## 次の節
"""

GOOD_README_JA = """- **Evaluate（評価）** — a
- **Evaluate Learning（評価と学習）** — b
- **Hyper Fast（超高速）** — c
- **Super Star（スーパースター）** — d
"""

GOOD_README_EN = "- **Evaluate** — a\n- **Evaluate Learning** — b\n- **Hyper Fast** — c\n- **Super Star** — d\n"

GOOD_ARCHITECTURE = "計画中のファミリー:\n\n- `evaluate`\n- `evaluate_learning`\n- `hyper_fast`\n- `super_star`\n"


# {"責務":"試験用の最小のリポジトリ文書を一時ディレクトリに作る","処理":["必要なディレクトリを作る","対応表・README・ARCHITECTURE を書き出す"],"引数":{"root":"作成先のディレクトリ","table":"対応表の本文","readme_ja":"README.md の本文","architecture":"ARCHITECTURE.md の本文"},"戻り値":{},"副作用":"root 配下にファイルを作る"}
def make_repo(root: Path, table: str = GOOD_TABLE, readme_ja: str = GOOD_README_JA,
              architecture: str = GOOD_ARCHITECTURE) -> None:
    """試験用の最小のリポジトリを作る。"""
    (root / "doc" / "ai").mkdir(parents=True)
    (root / "doc" / "architecture").mkdir(parents=True)
    (root / "doc" / "ai" / "AI_FAMILY_JAPANESE_MIGRATION_V1.md").write_text(table, encoding="utf-8")
    (root / "README.md").write_text(readme_ja, encoding="utf-8")
    (root / "README.en.md").write_text(GOOD_README_EN, encoding="utf-8")
    (root / "doc" / "architecture" / "ARCHITECTURE.md").write_text(architecture, encoding="utf-8")


# {"責務":"AIファミリー名の対応表の検査を試験する","処理":["実リポジトリと試験用の文書に対して検査を実行する","不正な文書で期待するエラー番号が出るかを確かめる"],"引数":{},"戻り値":{}}
class FamilyNameCheckTest(unittest.TestCase):
    """対応表の検査の試験。"""

    # {"責務":"実リポジトリの対応表が各文書と一致することを確かめる","処理":["試験用の入力を作る","検査を実行して結果を比較する"],"引数":{},"戻り値":{"結果":"check_names(ROOT) の結果が空"}}
    def test_repository_table_is_consistent(self) -> None:
        """実際のリポジトリの対応表が、各文書と一致することを確かめる。"""
        errors = CHECK.check_names(ROOT)
        self.assertEqual(errors, [])

    # {"責務":"正しい試験用文書が問題なしになることを確かめる","処理":["試験用の入力を作る","検査を実行して結果を比較する"],"引数":{},"戻り値":{"結果":"エラーなし"}}
    def test_good_fixture_passes(self) -> None:
        """正しい対応表を含む試験用リポジトリは問題なしになることを確かめる。"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root)
            self.assertEqual(CHECK.check_names(root), [])

    # {"責務":"README の日本語表示の不一致がNAME002になることを確かめる","処理":["試験用の入力を作る","検査を実行して結果を比較する"],"引数":{},"戻り値":{"結果":"NAME002 が1件出る"}}
    def test_japanese_name_mismatch_is_reported(self) -> None:
        """README.md の日本語表示が対応表と違う時にNAME002になることを確かめる。"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root, readme_ja=GOOD_README_JA.replace("超高速", "高速"))
            errors = CHECK.check_names(root)
            self.assertEqual(len(errors), 1)
            self.assertTrue(errors[0].startswith("NAME002"))

    # {"責務":"ASCII でない識別子がNAME001になることを確かめる","処理":["試験用の入力を作る","検査を実行して結果を比較する"],"引数":{},"戻り値":{"結果":"NAME001 が出る"}}
    def test_non_ascii_identifier_is_reported(self) -> None:
        """識別子が ASCII の token でない時にNAME001になることを確かめる。"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root, table=GOOD_TABLE.replace("`hyper_fast`", "`超高速`"))
            errors = CHECK.check_names(root)
            self.assertTrue(any(e.startswith("NAME001") for e in errors))

    # {"責務":"必須の識別子が無い時にNAME005になることを確かめる","処理":["試験用の入力を作る","検査を実行して結果を比較する"],"引数":{},"戻り値":{"結果":"NAME005 が出る"}}
    def test_missing_required_family_is_reported(self) -> None:
        """必須の識別子が対応表に無い時にNAME005になることを確かめる。"""
        table = "\n".join(line for line in GOOD_TABLE.splitlines() if "super_star" not in line)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            make_repo(root, table=table)
            errors = CHECK.check_names(root)
            self.assertTrue(any(e.startswith("NAME005") for e in errors))

    # {"責務":"見出しが無い時に None を返すことを確かめる","処理":["試験用の入力を作る","検査を実行して結果を比較する"],"引数":{},"戻り値":{"結果":"None"}}
    def test_missing_heading_returns_none(self) -> None:
        """対応表の見出しが無い時は None を返すことを確かめる。"""
        self.assertIsNone(CHECK.read_table("# 見出しなし\n"))


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
