"""共通メタデータ kadoka.ai_metadata.v1 の検査を確かめる（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import contextlib
import copy
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "family_metadata" / "script"))

import validate_metadata as vm


# {
#   "責務": {"FamilyMetadataTest": "共通メタデータの必須項目・任意項目・拡張点・規則を確かめる"},
#   "処理": ["同梱の将棋例が合格することを確認する", "規則違反ごとに期待するエラーコードが出ることを確認する"],
#   "補足": ["一時ファイルは tempfile で作り、リポジトリの内容は変更しない"]
# }
class FamilyMetadataTest(unittest.TestCase):
    # {
    #   "責務": {"_base": "検査が合格する最小限の将棋メタデータを作る"},
    #   "処理": ["必須項目と任意項目を含む辞書を返す"],
    #   "戻り値": "将棋の例に準じた dict",
    #   "補足": ["同梱例 models/examples/family_metadata.json と同じ値を使う"]
    # }
    @staticmethod
    def _base() -> dict:
        return {
            "format": "kadoka.ai_metadata.v1",
            "model_id": "kadoka.shogi.example",
            "model_name": "Kadoka Shogi Example",
            "model_version": "0.1.0",
            "architecture": "evaluation_search",
            "game": "shogi",
            "license": {"technical": "MIT"},
            "created_at": "2026-09-16",
            "dataset_provenance": [
                {"dataset_id": "ds-1", "recipe_id": "r-1", "sha256": "ab"}
            ],
            "source": {"repository": "tomiya7688/Kadoka-shougi-ai"},
            "distribution": {"kind": "bundled"},
        }

    # {
    #   "責務": {"_codes": "辞書をファイルに書き、検査結果のエラーコード一覧を返す"},
    #   "引数": {"data": "書き出す JSON の値"},
    #   "戻り値": "エラーメッセージから META の後の番号だけを抜き出した list"
    # }
    def _codes(self, data: object) -> list[str]:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "metadata.json"
            path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
            errors = vm.validate(path, "shogi")
        codes = []
        for error in errors:
            token = error.split("META", 1)[1].split(" ", 1)[0]
            codes.append(token)
        return codes

    # {
    #   "責務": {"test_bundled_example_passes": "同梱の将棋例が合格することを確かめる"},
    #   "処理": ["models/examples/family_metadata.json を検査する"],
    #   "戻り値": "エラーが無いこと"
    # }
    def test_bundled_example_passes(self) -> None:
        path = REPO / "models" / "examples" / "family_metadata.json"
        self.assertEqual(vm.validate(path, "shogi"), [])

    # {
    #   "責務": {"test_base_passes": "最小限の正しいメタデータが合格することを確かめる"},
    #   "処理": ["_base の値をそのまま検査する"],
    #   "戻り値": "エラーが無いこと"
    # }
    def test_base_passes(self) -> None:
        self.assertEqual(self._codes(self._base()), [])

    # {
    #   "責務": {"test_game_extension_and_unknown_fields_are_allowed": "ゲーム固有の拡張点と未知の項目が許可されることを確かめる"},
    #   "処理": ["game_extension と独自の項目を追加して検査する"],
    #   "戻り値": "エラーが無いこと"
    # }
    def test_game_extension_and_unknown_fields_are_allowed(self) -> None:
        data = self._base()
        data["game_extension"] = {"shogi_eval": "nnue-like", "book": "none"}
        data["unknown_custom"] = 3
        self.assertEqual(self._codes(data), [])

    # {
    #   "責務": {"test_game_extension_must_be_object": "game_extension がオブジェクトでなければ拒否されることを確かめる"},
    #   "処理": ["文字列を入れて META107 を確認する"],
    #   "戻り値": "META107 が出ること"
    # }
    def test_game_extension_must_be_object(self) -> None:
        data = self._base()
        data["game_extension"] = "shogi"
        self.assertEqual(self._codes(data), ["107"])

    # {
    #   "責務": {"test_license_object_and_string": "license が文字列とオブジェクトの両方で扱えることを確かめる"},
    #   "処理": ["文字列の license と technical の無い object を検査する"],
    #   "戻り値": "文字列は合格し、technical の無い object は META106 になること"
    # }
    def test_license_object_and_string(self) -> None:
        data = self._base()
        data["license"] = "MIT"
        self.assertEqual(self._codes(data), [])
        data["license"] = {"character": "CC-BY"}
        self.assertEqual(self._codes(data), ["106"])

    # {
    #   "責務": {"test_provenance_requires_dataset_id": "dataset_provenance の各要素に dataset_id が必要なことを確かめる"},
    #   "処理": ["dataset_id の無い要素と文字列の要素を検査する"],
    #   "戻り値": "両方とも META111 になること"
    # }
    def test_provenance_requires_dataset_id(self) -> None:
        data = self._base()
        data["dataset_provenance"] = [{"recipe_id": "r-1"}, "ds-1"]
        self.assertEqual(self._codes(data), ["111", "111"])

    # {
    #   "責務": {"test_created_at_format": "created_at が YYYY-MM-DD であることを確かめる"},
    #   "処理": ["不正な日付形式を検査する"],
    #   "戻り値": "META110 が出ること"
    # }
    def test_created_at_format(self) -> None:
        data = self._base()
        data["created_at"] = "2026/09/16"
        self.assertEqual(self._codes(data), ["110"])

    # {
    #   "責務": {"test_absolute_path_is_rejected": "端末固有の絶対パスが含まれると拒否されることを確かめる"},
    #   "処理": ["Unix の絶対パス、Windows の絶対パス、file:// を順に入れて検査する"],
    #   "戻り値": "いずれも META109 になること"
    # }
    def test_absolute_path_is_rejected(self) -> None:
        for value in ("/home/user/model.bin", "C:\\models\\a.bin", "file:///tmp/x"):
            with self.subTest(value=value):
                data = self._base()
                data["source"] = {"local_path": value}
                self.assertEqual(self._codes(data), ["109"])

    # {
    #   "責務": {"test_https_url_is_not_a_path": "https の URL は絶対パスとして誤検出されないことを確かめる"},
    #   "処理": ["source_url に https の URL を入れて検査する"],
    #   "戻り値": "エラーが無いこと"
    # }
    def test_https_url_is_not_a_path(self) -> None:
        data = self._base()
        data["distribution"] = {
            "kind": "external",
            "source_url": "https://example.invalid/m.bin",
        }
        self.assertEqual(self._codes(data), [])

    # {
    #   "責務": {"test_absolute_path_inside_text_is_rejected": "文中に埋め込まれた絶対パスが拒否されることを確かめる"},
    #   "処理": ["'see /home/u/x' のような文と ~/ の値を入れて検査する"],
    #   "戻り値": "いずれも META109 になること"
    # }
    def test_absolute_path_inside_text_is_rejected(self) -> None:
        for value in ("see /home/u/x", "weights in ~/models/a.bin"):
            with self.subTest(value=value):
                data = self._base()
                data["source"] = {"note": value}
                self.assertEqual(self._codes(data), ["109"])

    # {
    #   "責務": {"test_unc_path_is_rejected": "UNC 形式の共有パスが拒否されることを確かめる"},
    #   "処理": ["\\\\server\\share\\model.bin を入れて検査する"],
    #   "戻り値": "META109 になること"
    # }
    def test_unc_path_is_rejected(self) -> None:
        data = self._base()
        data["source"] = {"local_path": "\\\\server\\share\\model.bin"}
        self.assertEqual(self._codes(data), ["109"])

    # {
    #   "責務": {"test_nonexistent_date_is_rejected": "暦に存在しない created_at が拒否されることを確かめる"},
    #   "処理": ["2026-02-30 を入れて検査する"],
    #   "戻り値": "META110 になること"
    # }
    def test_nonexistent_date_is_rejected(self) -> None:
        data = self._base()
        data["created_at"] = "2026-02-30"
        self.assertEqual(self._codes(data), ["110"])

    # {
    #   "責務": {"test_optional_types":"任意項目の型が違う場合に拒否されることを確かめる"},
    #   "処理": ["format_version の型、search_config の型、benchmark_results の型を崩して検査する"],
    #   "戻り値": "META112、META107、META108 がそれぞれ出ること"
    # }
    def test_optional_types(self) -> None:
        data = self._base()
        data["format_version"] = 1
        self.assertEqual(self._codes(data), ["112"])
        data = self._base()
        data["search_config"] = []
        self.assertEqual(self._codes(data), ["107"])
        data = self._base()
        data["benchmark_results"] = {}
        self.assertEqual(self._codes(data), ["108"])

    # {
    #   "責務": {"test_required_fields_and_game": "必須項目と game の値の規則を確かめる"},
    #   "処理": ["format の誤り、空の model_id、未知の game、期待ゲームとの不一致を検査する"],
    #   "戻り値": "それぞれ META101、META102、META103、META104 になること"
    # }
    def test_required_fields_and_game(self) -> None:
        data = copy.deepcopy(self._base())
        data["format"] = "kadoka.ai_metadata.v0"
        self.assertEqual(self._codes(data), ["101"])
        data = self._base()
        data["model_id"] = " "
        self.assertEqual(self._codes(data), ["102"])
        data = self._base()
        data["game"] = "chess"
        self.assertEqual(self._codes(data), ["103", "104"])
        data = self._base()
        data["game"] = "othello"
        self.assertEqual(self._codes(data), ["104"])

    # {
    #   "責務": {"_manifest": "既存の将棋 model manifest（同梱例）を読む"},
    #   "処理": ["models/examples/model_manifest_v1.json を辞書として返す"],
    #   "戻り値": "model manifest の dict"
    # }
    @staticmethod
    def _manifest() -> dict:
        path = REPO / "models" / "examples" / "model_manifest_v1.json"
        return json.loads(path.read_text(encoding="utf-8"))

    # {
    #   "責務": {"test_bundled_metadata_matches_bundled_manifest": "同梱の metadata と既存 manifest が重複項目で一致することを確かめる"},
    #   "処理": ["同梱の metadata と model manifest を check_manifest_consistency に渡す"],
    #   "戻り値": "エラーが無いこと"
    # }
    def test_bundled_metadata_matches_bundled_manifest(self) -> None:
        path = REPO / "models" / "examples" / "family_metadata.json"
        metadata = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(vm.check_manifest_consistency(metadata, self._manifest(), "m"), [])

    # {
    #   "責務": {"test_manifest_mismatch_reports_each_field": "重複項目の値が違うとき、項目ごとのエラーコードが出ることを確かめる"},
    #   "処理": ["各項目を一つずつ既存 manifest と違う値にして検査する"],
    #   "戻り値": "META120 から META126 がそれぞれ出ること"
    # }
    def test_manifest_mismatch_reports_each_field(self) -> None:
        cases = {
            "120": ("model_id", "kadoka.shogi.other"),
            "121": ("model_version", "0.2.0"),
            "122": ("architecture", "search_only"),
            "123": ("license", {"technical": "Apache-2.0"}),
            "124": ("source", {"repository": "other/repo"}),
            "125": ("runtime_requirements", {"runtime": "other_runtime"}),
            "126": ("distribution", {"kind": "downloaded"}),
        }
        for code, (field, value) in cases.items():
            with self.subTest(code=code):
                data = copy.deepcopy(self._base())
                data["runtime_requirements"] = {"runtime": "kadoka_shogi_runtime"}
                data[field] = value
                errors = vm.check_manifest_consistency(data, self._manifest(), "m")
                self.assertEqual(len(errors), 1, errors)
                self.assertIn(f"META{code}", errors[0])

    # {
    #   "責務": {"test_missing_values_are_not_compared": "どちらかに無い項目は比べず、入れ子が辞書でなくても落ちないことを確かめる"},
    #   "処理": ["manifest に無い項目と、source が文字列の metadata を検査する"],
    #   "戻り値": "エラーが無いこと"
    # }
    def test_missing_values_are_not_compared(self) -> None:
        manifest = {"model_id": "kadoka.shogi.example", "model_version": "0.1.0"}
        data = copy.deepcopy(self._base())
        data["source"] = "not-an-object"
        self.assertEqual(vm.check_manifest_consistency(data, manifest, "m"), [])
        self.assertEqual(vm.check_manifest_consistency(data, self._manifest() | {"source_reference": None}, "m"), [])

    # {
    #   "責務": {"test_wrong_manifest_is_rejected": "model manifest でないファイルを --manifest に渡すと失敗することを確かめる"},
    #   "処理": ["空オブジェクト、配列、null、別の schema を一時ファイルに書いて main を実行する"],
    #   "戻り値": "終了コードが 1 で META127 が出ること"
    # }
    def test_wrong_manifest_is_rejected(self) -> None:
        example = REPO / "models" / "examples" / "family_metadata.json"
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "manifest.json"
            for text in ("{}", "[]", "null", '{"schema": "other"}'):
                with self.subTest(text=text):
                    path.write_text(text, encoding="utf-8")
                    argv = ["validate_metadata.py", str(example), "--manifest", str(path)]
                    output = io.StringIO()
                    with mock.patch.object(sys, "argv", argv), contextlib.redirect_stdout(output):
                        self.assertEqual(vm.main(), 1)
                    self.assertIn("META127", output.getvalue())


if __name__ == "__main__":
    unittest.main()
