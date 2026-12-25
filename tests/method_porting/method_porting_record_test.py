"""手法移植の記録形式（check_method_porting.py と METHOD_PORTING_PROVENANCE.md）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
DOC = REPO / "doc" / "architecture" / "METHOD_PORTING_PROVENANCE.md"

sys.path.insert(0, str(REPO / "tools" / "method_porting"))

import check_method_porting as cmp  # noqa: E402

# 試験で使う40桁のcommit SHA（Shougi PR #23 の merge commit。記入例と同じ値）。
_SHA = "c098c909a09438b19055a66e26f13113561eef46"


# {
#   "責務": {"DocumentMatchesSchemaTest": "記録テンプレートと記入例が RECORD_FIELDS と一致することを検査する"},
#   "処理": ["実際の文書を読む", "テンプレート項目、記入例、既定の検査結果を比べる"]
# }
class DocumentMatchesSchemaTest(unittest.TestCase):
    """文書の記録テンプレートと記入例が RECORD_FIELDS と一致することを検査する。"""

    # {"責務": "実際の文書の全文を読み込む", "処理": ["文書を UTF-8 で読む"]}
    def setUp(self) -> None:
        """検査対象の文書を読み込む。"""
        self.text = DOC.read_text(encoding="utf-8")

    # {"責務": "テンプレートの項目が RECORD_FIELDS と同じ順で並ぶことを検査する", "戻り値": {"None": "不一致なら失敗する"}}
    def test_template_fields_match_record_fields(self) -> None:
        """テンプレートの項目が RECORD_FIELDS と同じ順で並ぶ。"""
        self.assertEqual(list(cmp.template_fields(self.text)), list(cmp.RECORD_FIELDS))

    # {"責務": "実際の文書が全検査を通ることを検査する", "戻り値": {"None": "違反があれば失敗する"}}
    def test_repository_doc_passes_validation(self) -> None:
        """実際の文書が全検査を通る。"""
        self.assertEqual(cmp.validate_text(self.text, str(DOC)), [])

    # {"責務": "記入例が1件あり、全項目を持つことを検査する", "戻り値": {"None": "不一致なら失敗する"}}
    def test_example_record_is_parsed_with_all_fields(self) -> None:
        """記入例が1件あり、全項目を持つ。"""
        records = cmp.parse_records(self.text)
        self.assertEqual(list(records), ["shogi-runtime-core-validation"])
        self.assertEqual(list(records["shogi-runtime-core-validation"]), list(cmp.RECORD_FIELDS))

    # {"責務": "既定の文書で main が終了コード0を返すことを検査する", "副作用": ["標準出力と標準エラーを捕捉する"]}
    def test_main_returns_zero_for_repository_doc(self) -> None:
        """既定の文書で終了コード0になる。"""
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(cmp.main([str(DOC)]), 0)
        self.assertIn("OK", out.getvalue())


# {
#   "責務": {"_record_block": "テスト用の記入例（record_id と、表に書く項目の辞書）を Markdown にする"},
#   "引数": {"record_id": "記録の識別子", "values": "表に書く（項目, 記録）の辞書"},
#   "戻り値": {"str": "記入例の Markdown 断片"}
# }
def _record_block(record_id: str, values: dict[str, str]) -> str:
    """テスト用の記入例（record_id と、表に書く項目の辞書）を Markdown にする。"""
    rows = "\n".join(f"| {field} | {value} |" for field, value in values.items())
    return f"### {record_id}\n\n| 項目 | 記録 |\n| --- | --- |\n{rows}\n"


# {
#   "責務": {"_document": "テンプレートと記入例だけを持つ最小の文書を作る"},
#   "引数": {"record_blocks": "記入例の Markdown", "template": "テンプレートの項目。省略時は RECORD_FIELDS"},
#   "戻り値": {"str": "最小の記録文書の全文"}
# }
def _document(record_blocks: str, template: tuple[str, ...] | None = None) -> str:
    """テンプレートと記入例だけを持つ最小の文書を作る。"""
    fields = cmp.RECORD_FIELDS if template is None else template
    template_rows = "\n".join(f"| {field} | [値] |" for field in fields)
    return (
        "# 記録\n\n## 記録テンプレート\n\n| 項目 | 記録 |\n| --- | --- |\n"
        f"{template_rows}\n\n## 記入例\n\n{record_blocks}\n## 以後\n"
    )


# {
#   "責務": {"_valid_values": "検査を通る項目の値を作る"},
#   "引数": {"state": "判断状態"},
#   "戻り値": {"dict[str, str]": "全項目を持つ記録の値"}
# }
def _valid_values(state: str = "保留") -> dict[str, str]:
    """検査を通る項目の値を作る。"""
    values = {field: "記録済み" for field in cmp.RECORD_FIELDS}
    values["判断状態"] = state
    return values


# {
#   "責務": {"ValidationRuleTest": "違反の検出（項目不足・空・角括弧の残り・判断状態・採用の条件）を検査する"},
#   "処理": ["1件の記録を含む最小の文書を作る", "違反の番号が含まれるかを確かめる"]
# }
class ValidationRuleTest(unittest.TestCase):
    """違反の検出（項目不足・空・角括弧の残り・判断状態・採用の条件）を検査する。"""

    # {"責務": "1件の記録を含む文書の違反を返す", "引数": {"values": "記録の値", "template": "テンプレートの項目"}, "戻り値": {"list[str]": "違反の並び"}}
    def _errors(self, values: dict[str, str], template: tuple[str, ...] | None = None) -> list[str]:
        """1件の記録を含む文書の違反を返す。"""
        return cmp.validate_text(_document(_record_block("sample", values), template), "doc")

    # {"責務": "保留の記録が合格することを検査する", "戻り値": {"None": "違反があれば失敗する"}}
    def test_valid_hold_record_passes(self) -> None:
        """保留の記録は合格する。"""
        self.assertEqual(self._errors(_valid_values("保留")), [])

    # {"責務": "項目が欠けると MPR101 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_missing_field_is_reported(self) -> None:
        """項目が欠けると MPR101 になる。"""
        values = _valid_values()
        del values["出典"]
        self.assertTrue(any("MPR101" in e and "出典" in e for e in self._errors(values)))

    # {"責務": "空の値が MPR103 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_empty_field_is_reported(self) -> None:
        """空の値は MPR103 になる。"""
        values = _valid_values()
        values["判断理由"] = ""
        self.assertTrue(any("MPR103" in e for e in self._errors(values)))

    # {"責務": "角括弧のまま残った値が MPR104 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_bracketed_template_value_is_reported(self) -> None:
        """角括弧のまま残った値は MPR104 になる。"""
        values = _valid_values()
        values["適用可能性"] = "[移植先でも成立する条件]"
        self.assertTrue(any("MPR104" in e for e in self._errors(values)))

    # {"責務": "許容されない判断状態が MPR105 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_unknown_state_is_reported(self) -> None:
        """判断状態が許容値以外なら MPR105 になる。"""
        self.assertTrue(any("MPR105" in e for e in self._errors(_valid_values("未定"))))

    # {"責務": "採用で利用条件が未確認なら MPR106 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_adoption_with_unconfirmed_license_is_reported(self) -> None:
        """採用でライセンスが未確認なら MPR106 になる。"""
        values = _valid_values("採用")
        values["ライセンス・根拠"] = "未確認"
        values["実装・検証証跡"] = "PR #1"
        self.assertTrue(any("MPR106" in e for e in self._errors(values)))

    # {"責務": "採用で証跡が該当なしなら MPR107 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_adoption_without_evidence_is_reported(self) -> None:
        """採用で実装・検証証跡が該当なしなら MPR107 になる。"""
        values = _valid_values("採用")
        values["実装・検証証跡"] = cmp.NOT_APPLICABLE
        self.assertTrue(any("MPR107" in e for e in self._errors(values)))

    # {"責務": "採用で利用条件と証跡があれば合格することを検査する", "戻り値": {"None": "違反があれば失敗する"}}
    def test_adoption_with_license_and_evidence_passes(self) -> None:
        """採用で利用条件と証跡があれば合格する。"""
        values = _valid_values("採用")
        values["不変の参照"] = _SHA
        values["実装・検証証跡"] = "PR #1"
        self.assertEqual(self._errors(values), [])

    # {"責務": "採用で不変の参照が無いと MPR108 になることを検査する（Issue #60）", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_adoption_without_immutable_reference_is_reported(self) -> None:
        """採用で不変の参照（SHA・release・論文版）が無いと MPR108 になる（Issue #60）。"""
        values = _valid_values("採用")
        values["不変の参照"] = "main ブランチの最新"
        values["実装・検証証跡"] = "PR #1"
        self.assertTrue(any("MPR108" in e for e in self._errors(values)))

    # {"責務": "採用で release 表記の不変の参照は合格することを検査する（Issue #60）", "戻り値": {"None": "違反があれば失敗する"}}
    def test_adoption_with_release_reference_passes(self) -> None:
        """採用で release 表記の不変の参照は合格する（Issue #60）。"""
        values = _valid_values("採用")
        values["不変の参照"] = "release v1.2.0"
        values["実装・検証証跡"] = "PR #1"
        self.assertEqual(self._errors(values), [])

    # {"責務": "保留で不変の参照が無くても合格することを検査する（Issue #60）", "戻り値": {"None": "違反があれば失敗する"}}
    def test_hold_without_immutable_reference_passes(self) -> None:
        """保留では不変の参照が無くても合格する（Issue #60）。"""
        values = _valid_values("保留")
        values["不変の参照"] = "未取得"
        self.assertEqual(self._errors(values), [])

    # {"責務": "テンプレートの項目の不一致が MPR001 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_template_drift_is_reported(self) -> None:
        """テンプレートの項目が RECORD_FIELDS と違うと MPR001 になる。"""
        drifted = cmp.RECORD_FIELDS[:-1]
        errors = self._errors(_valid_values(), template=drifted)
        self.assertTrue(any("MPR001" in e for e in errors))

    # {"責務": "記入例が無いと MPR002 になることを検査する", "戻り値": {"None": "検出されなければ失敗する"}}
    def test_no_record_is_reported(self) -> None:
        """記入例が無いと MPR002 になる。"""
        errors = cmp.validate_text(_document(""), "doc")
        self.assertTrue(any("MPR002" in e for e in errors))

    # {"責務": "main が違反の有無で 1 と 0 を返すことを検査する", "処理": ["違反のある文書と正常な文書を一時ディレクトリに書く"]}
    def test_main_returns_one_and_zero_for_file_results(self) -> None:
        """main は違反のある文書で 1、正常な文書で 0 を返す。"""
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "bad.md"
            good = Path(tmp) / "good.md"
            bad.write_text(_document(_record_block("sample", {})), encoding="utf-8")
            good.write_text(_document(_record_block("sample", _valid_values())), encoding="utf-8")
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(cmp.main([str(bad)]), 1)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(cmp.main([str(good)]), 0)


if __name__ == "__main__":
    unittest.main()
