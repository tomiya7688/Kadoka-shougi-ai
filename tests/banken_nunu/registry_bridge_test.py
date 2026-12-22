"""番犬ヌーヌーの登録 bridge（dataset-add）を実行ファイルで通す検査（分割 4）。

使い方: registry_bridge_test.py <kadoka_banken_nunu_bridge の実行ファイル>
標準ライブラリの unittest のみを使い、一時ディレクトリへだけ書く。
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bnt  # noqa: E402
from specialist import SpecialistModel  # noqa: E402
import package as pk  # noqa: E402
import registry_bridge as rb  # noqa: E402
import territory_dataset as td  # noqa: E402

BRIDGE: list[str] = []
GEN_CONFIG = {"anchor_ratio": 0.7, "total_games": 10, "base_seed": 1}


def recipe_row(seed: int = 7, license_text: str = "internal") -> str:
    territory = bnt.OpeningTerritory(
        territory_id="t1",
        game_id="shogi",
        ruleset="standard",
        canonical_routes=(("7g7f",),),
        anchor_positions=("anchor_a",),
        allowed_variations=(),
        max_opening_ply=4,
    )
    config_hash = td.config_hash(GEN_CONFIG)
    raw = {
        "territory_id": "t1",
        "anchor_id": "anchor_a",
        "route_id": "r1",
        "generation": 0,
        "opponent": "league_a",
        "source": "self",
        "deviation_ply": -1,
        "territory_state_at_start": "ROUTE",
        "familiarity": 0.5,
        "seed": seed,
        "config_hash": config_hash,
    }
    recipe = td.build_recipe(territory, GEN_CONFIG, {}, [raw], "2026-12-22T00:00:00Z", license_text)
    return rb.metadata_to_row(rb.DATASET_FIELDS, td.recipe_dataset_values(recipe))


class DatasetAddBridgeTest(unittest.TestCase):
    def test_add_then_exists_then_conflict(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            row = recipe_row()
            self.assertEqual(rb.run_registry_add(BRIDGE, "dataset-add", tmp, row), "added")
            self.assertEqual(rb.run_registry_add(BRIDGE, "dataset-add", tmp, row), "exists")
            # 同じ dataset_id で内容（利用条件）が違えば失敗する
            with self.assertRaises(rb.RegistryBridgeError):
                rb.run_registry_add(BRIDGE, "dataset-add", tmp, recipe_row(license_text="other"))

    def test_bad_rows_fail(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(rb.RegistryBridgeError):
                rb.run_registry_add(BRIDGE, "dataset-add", tmp, "1\t2\t3")
            with self.assertRaises(rb.RegistryBridgeError):
                rb.run_registry_add(BRIDGE, "dataset-add", tmp, "")


def package_values(license_text: str = "internal") -> dict[str, object]:
    specialist = SpecialistModel(
        model_id="banken_nunu_specialist_t1",
        model_version="1",
        dataset_id="a" * 16,
        config_hash="b" * 64,
        sample_count=10,
        artifact_path="specialist.bin",
        artifact_sha256="c" * 64,
    )
    package = pk.BankenNunuPackage(
        territory_id="t1",
        specialist=specialist,
        opening_book_sha256="d" * 64,
        fallback_model_id="",
        policy=bnt.FamiliarityPolicy(),
        medium_prefers="specialist",
        license=license_text,
        min_memory_mb=512,
        min_threads=1,
    )
    return pk.model_values(package, "1")


class ModelAddBridgeTest(unittest.TestCase):
    def test_add_then_exists_then_conflict(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            values = package_values()
            self.assertEqual(rb.register_model(BRIDGE, tmp, values), "added")
            self.assertEqual(rb.register_model(BRIDGE, tmp, values), "exists")
            # 同じ model_id と版で内容（利用条件）が違えば失敗する
            with self.assertRaises(rb.RegistryBridgeError):
                rb.register_model(BRIDGE, tmp, package_values(license_text="other"))

    def test_bad_model_rows_fail(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(rb.RegistryBridgeError):
                rb.run_registry_add(BRIDGE, "model-add", tmp, "1\t2\t3")
            with self.assertRaises(rb.RegistryBridgeError):
                rb.run_registry_add(BRIDGE, "model-add", tmp, "")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: registry_bridge_test.py <kadoka_banken_nunu_bridge>", file=sys.stderr)
        sys.exit(2)
    BRIDGE.append(sys.argv[1])
    sys.argv = sys.argv[:1]
    unittest.main()
