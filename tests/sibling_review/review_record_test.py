"""review_record_check.py と横展開Review記録の設計書を検査する unittest。

実行: python3 -I -m unittest discover -s tests/sibling_review -p review_record_test.py -v
"""

from __future__ import annotations

import copy
import contextlib
import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

# tools/sibling_review を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "sibling_review"))

import review_record_check  # noqa: E402

DOC_PATH = REPO_ROOT / "doc" / "architecture" / "SIBLING_METHOD_REVIEW_V1.md"
TEMPLATE_PATH = REPO_ROOT / "tools" / "sibling_review" / "review_record_template.json"


# {
#   "責務": {"load_example": "設計書の記入例（最初の json コードブロック）を読む"},
#   "処理": ["設計書を読む", "json コードブロックを探す", "JSON として解析する"],
#   "引数": {},
#   "戻り値": {"record": "記入例の辞書"},
#   "エラー": {}
# }
def load_example() -> dict:
    text = DOC_PATH.read_text(encoding="utf-8")
    match = re.search(r"```json\n(.*?)\n```", text, re.S)
    if match is None:
        raise AssertionError("設計書に json の記入例がありません")
    return json.loads(match.group(1))


# {
#   "責務": {"valid_record": "検査に合格する記録の見本を作る"},
#   "処理": ["記入例の写しを作る"],
#   "引数": {},
#   "戻り値": {"record": "合格する記録の辞書"},
#   "エラー": {}
# }
def valid_record() -> dict:
    return copy.deepcopy(load_example())


class ReviewRecordDocTest(unittest.TestCase):
    """設計書と検査の必須項目が一致することを確認する。"""

    # {
    #   "責務": {"test_example_passes": "設計書の記入例が検査に合格することを確認する"},
    #   "処理": ["記入例を読む", "validate_record の結果が空であることを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "記入例に不備があるとき"}
    # }
    def test_example_passes(self):
        self.assertEqual(review_record_check.validate_record(load_example()), [])

    # {
    #   "責務": {"test_doc_lists_every_required_field": "設計書の項目表に検査の必須項目がすべて載っていることを確認する"},
    #   "処理": ["設計書の本文を読む", "必須項目ごとに、表のバッククォート付き項目名があるか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "載っていない項目があるとき"}
    # }
    def test_doc_lists_every_required_field(self):
        text = DOC_PATH.read_text(encoding="utf-8")
        for field in review_record_check.REQUIRED_FIELDS + review_record_check.LICENSE_FIELDS:
            with self.subTest(field=field):
                self.assertIn(f"`{field}`", text)

    # {
    #   "責務": {"test_template_has_every_field_and_is_unfilled": "雛形が全項目を持ち、未記入の欄が検査で不備になることを確認する"},
    #   "処理": ["雛形を読む", "項目の集合が検査の必須項目と一致するか見る", "license の項目を見る", "validate_record が未記入と値の不備を返すか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "項目が一致しない、または雛形が合格してしまうとき"}
    # }
    def test_template_has_every_field_and_is_unfilled(self):
        template = json.loads(TEMPLATE_PATH.read_text(encoding="utf-8"))
        self.assertEqual(set(template), set(review_record_check.REQUIRED_FIELDS))
        self.assertEqual(set(template["license"]), set(review_record_check.LICENSE_FIELDS))
        errors = review_record_check.validate_record(template)
        self.assertNotEqual(errors, [])
        for field in review_record_check.REQUIRED_TEXT_FIELDS:
            with self.subTest(field=field):
                self.assertIn(f"{field} が未記入です", errors)
        self.assertIn("decision は 採用, 不採用, 保留 のいずれかにしてください", errors)

    # {
    #   "責務": {"test_doc_links_template_and_example": "設計書が雛形の場所と記入例を示し、雛形のファイルが存在することを確認する"},
    #   "処理": ["設計書の本文を読む", "雛形ファイルへのリンクがあるか見る", "雛形ファイルが存在するか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "リンクがない、またはファイルが存在しないとき"}
    # }
    def test_doc_links_template_and_example(self):
        text = DOC_PATH.read_text(encoding="utf-8")
        self.assertIn("tools/sibling_review/review_record_template.json", text)
        self.assertTrue(TEMPLATE_PATH.is_file())


class ReviewRecordValidateTest(unittest.TestCase):
    """validate_record の必須項目・値・採否とライセンスの整合を確認する。"""

    # {
    #   "責務": {"test_missing_required_field_is_reported": "必須項目を1つずつ消したとき、欠落として報告されることを確認する"},
    #   "処理": ["必須項目ごとに記録から削除する", "検査結果に欠落の説明が含まれるか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "欠落が報告されないとき"}
    # }
    def test_missing_required_field_is_reported(self):
        for field in review_record_check.REQUIRED_FIELDS:
            with self.subTest(field=field):
                record = valid_record()
                del record[field]
                errors = review_record_check.validate_record(record)
                self.assertTrue(any(field in message for message in errors), errors)

    # {
    #   "責務": {"test_missing_license_subfield_is_reported": "license の項目を1つずつ消したとき、欠落として報告されることを確認する"},
    #   "処理": ["license の項目ごとに削除する", "検査結果に欠落の説明が含まれるか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "欠落が報告されないとき"}
    # }
    def test_missing_license_subfield_is_reported(self):
        for field in review_record_check.LICENSE_FIELDS:
            with self.subTest(field=field):
                record = valid_record()
                del record["license"][field]
                errors = review_record_check.validate_record(record)
                self.assertTrue(any(f"license.{field}" in message for message in errors), errors)

    # {
    #   "責務": {"test_blank_and_unfilled_text_is_rejected": "空白だけの値と角括弧だけの雛形の値を不備にすることを確認する"},
    #   "処理": ["文字列項目に空白と角括弧の値を入れる", "未記入の説明が出るか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "未記入として扱われないとき"}
    # }
    def test_blank_and_unfilled_text_is_rejected(self):
        for value in ("", "   ", "[記入]"):
            with self.subTest(value=value):
                record = valid_record()
                record["cost"] = value
                errors = review_record_check.validate_record(record)
                self.assertIn("cost が未記入です", errors)

    # {
    #   "責務": {"test_target_game_must_be_othello_or_tetris": "target_game が Othello と Tetris 以外のとき不備にすることを確認する"},
    #   "処理": ["target_game に Shougi を入れる", "不備が出るか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "不備にならないとき"}
    # }
    def test_target_game_must_be_othello_or_tetris(self):
        record = valid_record()
        record["target_game"] = "Shougi"
        errors = review_record_check.validate_record(record)
        self.assertTrue(any(message.startswith("target_game") for message in errors), errors)
        record["target_game"] = "Tetris"
        self.assertEqual(review_record_check.validate_record(record), [])

    # {
    #   "責務": {"test_decision_must_be_known_value": "decision が採用・不採用・保留以外のとき不備にすることを確認する"},
    #   "処理": ["decision に未知の値を入れる", "不備が出るか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "不備にならないとき"}
    # }
    def test_decision_must_be_known_value(self):
        record = valid_record()
        record["decision"] = "たぶん採用"
        errors = review_record_check.validate_record(record)
        self.assertTrue(any(message.startswith("decision") for message in errors), errors)

    # {
    #   "責務": {"test_adopt_requires_confirmed_license": "採用のときライセンスが確認済みでなければ不備にし、保留なら許すことを確認する"},
    #   "処理": ["採用で未確認と矛盾に変える", "不備が出るか見る", "保留に変えて不備が無いか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "採否とライセンスの整合が違うとき"}
    # }
    def test_adopt_requires_confirmed_license(self):
        record = valid_record()
        record["decision"] = "採用"
        for status in ("未確認", "矛盾"):
            with self.subTest(status=status):
                record["license"]["status"] = status
                errors = review_record_check.validate_record(record)
                self.assertIn("decision が採用のときは license.status を確認済みにしてください", errors)
        record["license"]["status"] = "確認済み"
        self.assertEqual(review_record_check.validate_record(record), [])
        record["decision"] = "保留"
        record["license"]["status"] = "未確認"
        self.assertEqual(review_record_check.validate_record(record), [])

    # {
    #   "責務": {"test_unknown_keys_are_rejected": "許可されていない項目を不備にすることを確認する"},
    #   "処理": ["記録と license に余分な項目を入れる", "不備が出るか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "余分な項目が不備にならないとき"}
    # }
    def test_unknown_keys_are_rejected(self):
        record = valid_record()
        record["extra"] = "余分"
        record["license"]["extra"] = "余分"
        errors = review_record_check.validate_record(record)
        self.assertIn("許可されていない項目があります: extra", errors)
        self.assertIn("license に許可されていない項目があります: extra", errors)

    # {
    #   "責務": {"test_non_object_is_rejected": "最上位がオブジェクトでないとき不備にすることを確認する"},
    #   "処理": ["配列と文字列を検査する", "不備が出るか見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "不備にならないとき"}
    # }
    def test_non_object_is_rejected(self):
        for value in ([], "text"):
            with self.subTest(value=value):
                self.assertTrue(review_record_check.validate_record(value))


class ReviewRecordCliTest(unittest.TestCase):
    """main の終了コードと表示を確認する。"""

    # {
    #   "責務": {"write_json": "検査用の JSON ファイルを一時ディレクトリに書く"},
    #   "処理": ["指定の内容を UTF-8 で書く"],
    #   "引数": {"directory": "一時ディレクトリ", "name": "ファイル名", "content": "書く内容（文字列）"},
    #   "戻り値": {"path": "書いたファイルのパス"},
    #   "エラー": {}
    # }
    def write_json(self, directory: Path, name: str, content: str) -> Path:
        path = directory / name
        path.write_text(content, encoding="utf-8")
        return path

    # {
    #   "責務": {"test_exit_codes": "合格・不備・読めないファイルの終了コードを確認する"},
    #   "処理": ["合格の記録、不備の記録、壊れた JSON を検査する", "0、1、2 の終了コードを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "終了コードが違うとき"}
    # }
    def test_exit_codes(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            good = self.write_json(directory, "good.json", json.dumps(load_example(), ensure_ascii=False))
            bad_record = valid_record()
            del bad_record["cost"]
            bad = self.write_json(directory, "bad.json", json.dumps(bad_record, ensure_ascii=False))
            broken = self.write_json(directory, "broken.json", "{not json")
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(review_record_check.main([str(good)]), 0)
                self.assertEqual(review_record_check.main([str(bad)]), 1)
                self.assertEqual(review_record_check.main([str(broken)]), 2)
                self.assertEqual(review_record_check.main([str(good), str(bad)]), 1)
                self.assertEqual(review_record_check.main([str(directory / "missing.json")]), 2)

    # {
    #   "責務": {"test_messages_name_the_missing_field": "不備の表示に欠けている項目名が出ることを確認する"},
    #   "処理": ["cost を消した記録を検査し、標準出力を読む"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AssertionError": "項目名が表示されないとき"}
    # }
    def test_messages_name_the_missing_field(self):
        with tempfile.TemporaryDirectory() as tmp:
            record = valid_record()
            del record["cost"]
            path = self.write_json(Path(tmp), "record.json", json.dumps(record, ensure_ascii=False))
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                review_record_check.main([str(path)])
            self.assertIn("必須項目がありません: cost", out.getvalue())


if __name__ == "__main__":
    unittest.main()
