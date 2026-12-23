"""AI Technique Manifest v1 の検証と AI Pool 変換の単体テスト。"""

from __future__ import annotations

import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "technique_manifest"))

import validate_technique_manifest as tm  # noqa: E402

EXAMPLES = REPO / "tools" / "technique_manifest" / "examples"


def _valid() -> dict:
    """有効な manifest の雛形を返す（テストごとに深いコピーを使う）。"""
    return json.loads((EXAMPLES / "alpha_beta_search.json").read_text(encoding="utf-8"))


class TechniqueManifestTest(unittest.TestCase):
    """manifest の検証規則と AI Pool 変換を確かめる。"""

    @classmethod
    def setUpClass(cls) -> None:
        cls.schema = tm.load_schema()

    def assert_invalid(self, data: dict, code: str) -> None:
        """manifest が指定したコードの問題で拒否されることを確かめる。"""
        errors = tm.validate_manifest(data, self.schema)
        self.assertTrue(any(f" {code} " in line for line in errors), errors)

    def test_examples_are_valid(self) -> None:
        """同梱の例がすべて有効であることを確かめる。"""
        for path in sorted(EXAMPLES.glob("*.json")):
            with self.subTest(path=path.name):
                self.assertEqual(tm.validate_file(path, self.schema), [])

    def test_valid_manifest_has_no_errors(self) -> None:
        """雛形がそのまま有効であることを確かめる。"""
        self.assertEqual(tm.validate_manifest(_valid(), self.schema), [])

    def test_non_object_root_is_rejected(self) -> None:
        """ルートがオブジェクトでなければ拒否することを確かめる。"""
        self.assertTrue(tm.validate_manifest([], self.schema)[0].endswith("TM001 ルートはオブジェクトである必要があります"))

    def test_missing_required_key_is_rejected(self) -> None:
        """必須項目が無い時に TM002 で拒否することを確かめる。"""
        data = _valid()
        del data["strengths"]
        self.assert_invalid(data, "TM002")

    def test_unknown_key_is_rejected(self) -> None:
        """未知の項目（checkpoint の実体など）を TM003 で拒否することを確かめる。"""
        data = _valid()
        data["checkpoint_path"] = "models/a.bin"
        self.assert_invalid(data, "TM003")

    def test_unsupported_schema_version_is_rejected(self) -> None:
        """schema_version が 1 以外なら TM005 で拒否することを確かめる。"""
        data = _valid()
        data["schema_version"] = 2
        self.assert_invalid(data, "TM005")

    def test_bool_is_not_accepted_as_schema_version(self) -> None:
        """真偽値を schema_version として受け付けないことを確かめる。"""
        data = _valid()
        data["schema_version"] = True
        self.assert_invalid(data, "TM005")

    def test_bad_technique_id_is_rejected(self) -> None:
        """technique_id が小文字英数字とアンダースコア以外なら TM011 で拒否することを確かめる。"""
        data = _valid()
        data["technique_id"] = "Alpha-Beta"
        self.assert_invalid(data, "TM011")

    def test_unknown_game_is_rejected(self) -> None:
        """許可されていないゲームを TM012 で拒否することを確かめる。"""
        data = _valid()
        data["applicable_games"] = ["chess"]
        self.assert_invalid(data, "TM012")

    def test_duplicate_game_is_rejected(self) -> None:
        """同じゲームを重ねて書くと TM015 で拒否することを確かめる。"""
        data = _valid()
        data["applicable_games"] = ["shogi", "shogi"]
        self.assert_invalid(data, "TM015")

    def test_training_cost_must_match_training_required(self) -> None:
        """学習の要否と学習費用が食い違うと TM020 で拒否することを確かめる。"""
        data = _valid()
        data["training_cost"] = "high"
        self.assert_invalid(data, "TM020")
        data = _valid()
        data["training_required"] = True
        self.assert_invalid(data, "TM020")

    def test_trainable_technique_needs_checkpoint_support(self) -> None:
        """学習が必要で checkpoint に非対応なら TM021 で拒否することを確かめる。"""
        data = _valid()
        data["training_required"] = True
        data["training_cost"] = "low"
        data["checkpoint_support"] = False
        self.assert_invalid(data, "TM021")

    def test_variants_need_a_cpu_fallback(self) -> None:
        """CPU で動く variant が無ければ TM025 で拒否することを確かめる。"""
        data = _valid()
        data["variants"] = [{"variant_id": "gpu_heavy", "device": "gpu", "weight": "heavy"}]
        self.assert_invalid(data, "TM025")

    def test_variant_device_and_weight_are_enums(self) -> None:
        """variant の device と weight が許可値以外なら TM012 で拒否することを確かめる。"""
        data = _valid()
        data["variants"][0]["device"] = "tpu"
        self.assert_invalid(data, "TM012")

    def test_duplicate_variant_id_is_rejected(self) -> None:
        """variant_id の重複を TM015 で拒否することを確かめる。"""
        data = _valid()
        data["variants"].append(copy.deepcopy(data["variants"][0]))
        self.assert_invalid(data, "TM015")

    def test_license_and_source_are_required(self) -> None:
        """出典のライセンスが無ければ TM002 で拒否することを確かめる。"""
        data = _valid()
        del data["source"]["license"]
        self.assert_invalid(data, "TM002")

    def test_empty_strengths_are_rejected(self) -> None:
        """長所が空配列なら TM014 で拒否することを確かめる。"""
        data = _valid()
        data["strengths"] = []
        self.assert_invalid(data, "TM014")

    def test_output_kind_is_enum(self) -> None:
        """出力の種類が許可値以外なら TM012 で拒否することを確かめる。"""
        data = _valid()
        data["output_contract"]["kind"] = "sound"
        self.assert_invalid(data, "TM012")

    def test_approved_review_must_cover_all_games(self) -> None:
        """承認は全対象ゲームのレビューが揃う時だけ許すことを確かめる。"""
        data = _valid()
        data["applicable_games"] = ["shogi", "othello"]
        data["cross_game_review"] = {"status": "approved", "reviewed_games": ["shogi"]}
        self.assert_invalid(data, "TM023")
        data["cross_game_review"]["reviewed_games"] = ["shogi", "othello"]
        self.assertEqual(tm.validate_manifest(data, self.schema), [])

    def test_reviewed_games_must_be_applicable(self) -> None:
        """対象外のゲームを reviewed_games に入れると TM022 で拒否することを確かめる。"""
        data = _valid()
        data["cross_game_review"] = {"status": "in_review", "reviewed_games": ["tetris"]}
        self.assert_invalid(data, "TM022")

    def test_adapter_capability_pattern_is_checked(self) -> None:
        """Game Adapter の capability 名の形式を TM011 で確かめることを確かめる。"""
        data = _valid()
        data["adapter_capabilities"] = ["Legal Moves"]
        self.assert_invalid(data, "TM011")

    def test_invalid_file_reports_parse_error(self) -> None:
        """JSON として読めないファイルは TM000 で報告することを確かめる。"""
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / "broken.json"
            target.write_text("{", encoding="utf-8")
            errors = tm.validate_file(target, self.schema)
        self.assertTrue(any(" TM000 " in line for line in errors), errors)

    def test_ai_pool_entry_keeps_license_and_no_checkpoint(self) -> None:
        """AI Pool 変換がライセンスを保持し、checkpoint の項目を含まないことを確かめる。"""
        entry = tm.to_ai_pool_entry(_valid(), self.schema)
        self.assertEqual(entry["technique_id"], "alpha_beta_search")
        self.assertEqual(entry["license"], "Apache-2.0")
        self.assertEqual(entry["applicable_games"], ["shogi"])
        self.assertNotIn("checkpoint_path", entry)
        self.assertFalse(entry["training_required"])

    def test_ai_pool_entry_rejects_invalid_manifest(self) -> None:
        """無効な manifest は AI Pool へ変換せず ValueError にすることを確かめる。"""
        data = _valid()
        data["license"] = "MIT"
        with self.assertRaises(ValueError):
            tm.to_ai_pool_entry(data, self.schema)


if __name__ == "__main__":
    unittest.main()
