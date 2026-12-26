"""registry_entry.py（manifest から Dataset Registry の登録項目への変換）を検査する unittest（Issue #428）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools を import できるようにする（learning_core は相対 import を使うため）。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

from learning_core import registry_entry  # noqa: E402
from league_dataset import export_games  # noqa: E402


# {
#   "責務": {"RegistryEntryTest": "manifest から Registry 登録項目への変換と検査を確かめる"},
#   "処理": ["正常な manifest の変換を調べる", "不正な項目の拒否を調べる", "export_games との規則の一致を調べる"],
#   "副作用": {}
# }
class RegistryEntryTest(unittest.TestCase):
    # {
    #   "責務": {"_manifest": "検査に使う正常な manifest を作る"},
    #   "処理": ["League Dataset Export が出す項目を持つ辞書を作る"],
    #   "引数": {"**changes": "上書きする項目"},
    #   "戻り値": {"manifest": "辞書"},
    #   "副作用": {}
    # }
    def _manifest(self, **changes: object) -> dict:
        manifest: dict = {
            "dataset_id": "league_2026_12_26",
            "source_type": "self_play",
            "generation": 0,
            "created_at": "2026-12-26T00:00:00Z",
            "license": "内部利用",
            "role": "training",
            "games_file_sha256": "a" * 64,
            "game_count": 2,
            "skipped_count": 0,
        }
        manifest.update(changes)
        return manifest

    # {
    #   "責務": {"test_converts_required_fields": "必要な項目だけを Registry 項目へ写すことを調べる"},
    #   "処理": ["変換結果に学習サイクル側だけの項目が無いことを調べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_converts_required_fields(self) -> None:
        entry = registry_entry.to_registry_entry(self._manifest())
        self.assertEqual(entry["dataset_id"], "league_2026_12_26")
        self.assertEqual(entry["role"], "training")
        self.assertNotIn("games_file_sha256", entry)
        self.assertNotIn("game_count", entry)
        self.assertNotIn("skipped_count", entry)

    # {
    #   "責務": {"test_copies_model_pairs": "モデル ID と版の対だけを写すことを調べる"},
    #   "処理": ["対で指定された場合に写すことを調べる", "対で無い場合に写さず拒否することを調べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_copies_model_pairs(self) -> None:
        entry = registry_entry.to_registry_entry(
            self._manifest(generator_model_id="g1", generator_model_version="v1")
        )
        self.assertEqual(entry["generator_model_id"], "g1")
        self.assertEqual(entry["generator_model_version"], "v1")
        with self.assertRaises(ValueError):
            registry_entry.to_registry_entry(self._manifest(opponent_model_id="o1"))

    # {
    #   "責務": {"test_rejects_invalid_fields": "規則に合わない項目を拒否することを調べる"},
    #   "処理": ["ID・予約名・source_type・generation・created_at・license・role を1つずつ壊して拒否を調べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_rejects_invalid_fields(self) -> None:
        bad_cases = [
            {"dataset_id": "Bad ID"},
            {"dataset_id": "con"},
            {"dataset_id": ""},
            {"source_type": "imported"},
            {"generation": 1},
            {"created_at": "2026-12-26 00:00:00"},
            {"license": "  "},
            {"role": "unknown"},
        ]
        for changes in bad_cases:
            with self.subTest(changes=changes):
                with self.assertRaises(ValueError):
                    registry_entry.to_registry_entry(self._manifest(**changes))

    # {
    #   "責務": {"test_rules_match_export": "ID の規則・予約名・用途が export_games と一致することを調べる"},
    #   "処理": ["正規表現の文字列、予約名の集合、用途の並びを比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_rules_match_export(self) -> None:
        self.assertEqual(registry_entry.DATASET_ID_PATTERN.pattern, export_games.DATASET_ID_PATTERN.pattern)
        self.assertEqual(registry_entry.RESERVED_NAMES, export_games.RESERVED_NAMES)
        self.assertEqual(registry_entry.ROLES, export_games.ROLES)


if __name__ == "__main__":
    unittest.main()
