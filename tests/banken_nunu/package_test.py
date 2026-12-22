"""番犬ヌーヌーの Package と model-add の値（分割 8）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import dataclasses
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bnt  # noqa: E402
import package as pk  # noqa: E402
import registry_bridge as rb  # noqa: E402
from specialist import SpecialistModel  # noqa: E402

SPECIALIST = SpecialistModel(
    model_id="banken_nunu_specialist_t1",
    model_version="1",
    dataset_id="a" * 16,
    config_hash="b" * 64,
    sample_count=10,
    artifact_path="specialist.bin",
    artifact_sha256="c" * 64,
)


def make_package(**changes) -> pk.BankenNunuPackage:
    base = pk.BankenNunuPackage(
        territory_id="t1",
        specialist=SPECIALIST,
        opening_book_sha256="d" * 64,
        fallback_model_id="",
        policy=bnt.FamiliarityPolicy(),
        medium_prefers="specialist",
        license="internal",
        min_memory_mb=512,
        min_threads=1,
    )
    return dataclasses.replace(base, **changes)


class PackageTest(unittest.TestCase):
    def test_json_is_fixed_and_hash_follows_content(self) -> None:
        first = make_package()
        self.assertEqual(pk.package_json(first), pk.package_json(make_package()))
        self.assertEqual(len(pk.package_sha256(first)), 64)
        changed = make_package(policy=bnt.FamiliarityPolicy(high_threshold=0.9))
        self.assertNotEqual(pk.package_sha256(first), pk.package_sha256(changed))

    def test_model_values_match_model_fields(self) -> None:
        values = pk.model_values(make_package(), "1")
        self.assertEqual(set(values), set(rb.MODEL_FIELDS))
        self.assertEqual(values["model_id"], "banken_nunu_t1")
        self.assertEqual(values["source_kind"], "user_trained")
        self.assertEqual(values["artifact_sha256"], pk.package_sha256(make_package()))
        self.assertEqual(values["source_reference"], "banken_nunu_specialist_t1@1")

    def test_row_is_built_in_field_order(self) -> None:
        row = rb.metadata_to_row(rb.MODEL_FIELDS, pk.model_values(make_package(), "1"))
        self.assertEqual(len(row.split("\t")), len(rb.MODEL_FIELDS))

    def test_invalid_values_are_rejected(self) -> None:
        bad_cases = [
            {"opening_book_sha256": "XYZ"},
            {"medium_prefers": "random"},
            {"license": ""},
            {"license": "a\tb"},
            {"min_threads": 0},
            {"min_memory_mb": -1},
            {"territory_id": "t..1"},
            {"territory_id": "-t1"},
            {"fallback_model_id": "bad id"},
        ]
        for changes in bad_cases:
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                make_package(**changes)

    def test_bad_specialist_hash_and_version_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            make_package(specialist=dataclasses.replace(SPECIALIST, artifact_sha256="C" * 64))
        with self.assertRaises(ValueError):
            pk.model_values(make_package(), "bad version")


if __name__ == "__main__":
    unittest.main()
