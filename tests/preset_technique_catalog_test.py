"""全手法カタログの検査（標準ライブラリの unittest）。

実行: python3 -m unittest tests/preset_technique_catalog_test.py -v
実ファイルの整合（JSON・内蔵カタログ・文書）と、不正な入力の拒否を確かめます。
"""

import copy
import importlib.util
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
CHECKER_PATH = REPO / "tools" / "check_preset_techniques.py"


def load_checker():
    # {
    #   責務: [load_checker: 検査ツールを import せずにモジュールとして読み込む]
    #   戻り値: [検査ツールのモジュール]
    #   副作用: [ファイルを読む]
    #   エラー: [ファイルが無いと ImportError 相当の例外]
    # }
    spec = importlib.util.spec_from_file_location("check_preset_techniques", CHECKER_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


CHECKER = load_checker()
REAL_CATALOG = CHECKER.load_json(CHECKER.DEFAULT_CATALOG)
REAL_BUILTIN = CHECKER.load_builtin_ids(CHECKER.DEFAULT_CLI)
REAL_DOC = CHECKER.DEFAULT_DOC.read_text(encoding="utf-8")


class PresetTechniqueCatalogTest(unittest.TestCase):
    # {
    #   "責務": { "PresetTechniqueCatalogTest": "全手法カタログの JSON・内蔵カタログ・文書の整合と、不正入力の拒否を確かめる" },
    #   "副作用": [],
    #   "エラー": {}
    # }

    def test_real_files_pass(self):
        # {
        #   "責務": "実ファイルの一覧・内蔵カタログ・文書が整合していることを確かめる",
        #   "処理": ["validate を実ファイルで実行する"],
        #   "エラー": { "AssertionError": "問題が1件でもあると失敗する" }
        # }
        problems = CHECKER.validate(REAL_CATALOG, REAL_BUILTIN, REAL_DOC)
        self.assertEqual(problems, [])

    def test_main_returns_zero_for_real_files(self):
        # {
        #   "責務": "既定のファイルで main が終了コード0を返すことを確かめる",
        #   "エラー": { "AssertionError": "終了コードが0でないと失敗する" }
        # }
        self.assertEqual(CHECKER.main([]), 0)

    def test_registered_ids_match_builtin(self):
        # {
        #   "責務": "登録済みの手法 ID が内蔵カタログの ID と一致することを確かめる",
        #   "エラー": { "AssertionError": "一致しないと失敗する" }
        # }
        registered = {t["id"] for t in REAL_CATALOG["techniques"] if t["status"] == "registered"}
        self.assertEqual(registered, REAL_BUILTIN)

    def test_wrong_schema_is_reported(self):
        # {
        #   "責務": "schema の誤りが問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        catalog = copy.deepcopy(REAL_CATALOG)
        catalog["schema"] = "other"
        problems = CHECKER.validate(catalog, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("schema" in p for p in problems))

    def test_duplicate_id_is_reported(self):
        # {
        #   "責務": "ID の重複が問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        catalog = copy.deepcopy(REAL_CATALOG)
        catalog["techniques"].append(copy.deepcopy(catalog["techniques"][0]))
        problems = CHECKER.validate(catalog, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("重複" in p for p in problems))

    def test_pending_without_depends_is_reported(self):
        # {
        #   "責務": "依存先の無い未実装が問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        catalog = copy.deepcopy(REAL_CATALOG)
        target = next(t for t in catalog["techniques"] if t["id"] == "nnue")
        target["depends_on"] = []
        problems = CHECKER.validate(catalog, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("依存先が必要" in p for p in problems))

    def test_registered_not_in_builtin_is_reported(self):
        # {
        #   "責務": "内蔵カタログに無い登録済みの手法が問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        catalog = copy.deepcopy(REAL_CATALOG)
        target = next(t for t in catalog["techniques"] if t["id"] == "nnue")
        target["status"] = "registered"
        target["depends_on"] = []
        problems = CHECKER.validate(catalog, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("一致しません" in p for p in problems))

    def test_missing_required_name_is_reported(self):
        # {
        #   "責務": "Issue #302 の手法名が欠けると問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        catalog = copy.deepcopy(REAL_CATALOG)
        catalog["techniques"] = [t for t in catalog["techniques"] if t["name"] != "NNUE"]
        problems = CHECKER.validate(catalog, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("NNUE" in p for p in problems))

    def test_bad_id_format_is_reported(self):
        # {
        #   "責務": "ID の形式誤り（大文字など）が問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        catalog = copy.deepcopy(REAL_CATALOG)
        catalog["techniques"][2]["id"] = "MuZero_WM"
        problems = CHECKER.validate(catalog, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("形式ではありません" in p for p in problems))

    def test_bad_issue_format_is_reported(self):
        # {
        #   "責務": "Issue 番号の形式誤りが問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        catalog = copy.deepcopy(REAL_CATALOG)
        catalog["techniques"][3]["issue"] = "302"
        problems = CHECKER.validate(catalog, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("#数字" in p for p in problems))

    def test_doc_without_name_is_reported(self):
        # {
        #   "責務": "文書に手法名が無いと問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        problems = CHECKER.validate(REAL_CATALOG, REAL_BUILTIN, REAL_DOC.replace("Transformer", "XXX"))
        self.assertTrue(any("手法名が書かれていません: Transformer" in p for p in problems))

    def test_empty_techniques_is_reported(self):
        # {
        #   "責務": "手法が空の一覧が問題として報告されることを確かめる",
        #   "エラー": { "AssertionError": "問題が出ないと失敗する" }
        # }
        problems = CHECKER.validate({"schema": CHECKER.SCHEMA, "schema_version": 1, "techniques": []}, REAL_BUILTIN, REAL_DOC)
        self.assertTrue(any("1 件以上" in p for p in problems))


if __name__ == "__main__":
    unittest.main()
