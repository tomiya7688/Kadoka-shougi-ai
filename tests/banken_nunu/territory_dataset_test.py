"""番犬ヌーヌーの Territory Dataset Recipe と provenance（分割 4）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bnt  # noqa: E402
import registry_bridge as rb  # noqa: E402
import territory_dataset as td  # noqa: E402

GEN_CONFIG = {"anchor_ratio": 0.7, "total_games": 10, "base_seed": 1}
HASH = td.config_hash(GEN_CONFIG)


def territory() -> bnt.OpeningTerritory:
    return bnt.OpeningTerritory(
        territory_id="t1",
        game_id="shogi",
        ruleset="standard",
        canonical_routes=(("7g7f", "3c3d"),),
        anchor_positions=("anchor_a",),
        allowed_variations=(("7g7f", "3c3d", "2g2f"),),
        max_opening_ply=4,
    )


def raw(**overrides: object) -> dict[str, object]:
    base: dict[str, object] = {
        "territory_id": "t1",
        "anchor_id": "anchor_a",
        "route_id": "r1",
        "generation": 0,
        "opponent": "league_a",
        "source": "self",
        "deviation_ply": -1,
        "territory_state_at_start": "ROUTE",
        "familiarity": 0.5,
        "seed": 42,
        "config_hash": HASH,
    }
    base.update(overrides)
    return base


class ProvenanceTest(unittest.TestCase):
    def test_valid_record_is_parsed(self) -> None:
        item = td.parse_provenance(raw())
        self.assertEqual(item.source, "self")
        self.assertEqual(item.seed, 42)

    def test_missing_or_extra_keys_are_rejected(self) -> None:
        missing = raw()
        del missing["seed"]
        with self.assertRaises(ValueError):
            td.parse_provenance(missing)
        with self.assertRaises(ValueError):
            td.parse_provenance(raw(extra=1))

    def test_invalid_values_are_rejected(self) -> None:
        for bad in (
            raw(source="unknown"),
            raw(territory_state_at_start="NOWHERE"),
            raw(familiarity=1.5),
            raw(familiarity=float("nan")),
            raw(config_hash="abc"),
            raw(seed=-1),
            raw(deviation_ply=-2),
            raw(generation=True),
            raw(territory_id=""),
        ):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    td.parse_provenance(bad)

    def test_anchor_id_may_be_empty_for_full_games(self) -> None:
        self.assertEqual(td.parse_provenance(raw(anchor_id="")).anchor_id, "")

    def test_external_needs_approval(self) -> None:
        item = td.parse_provenance(raw(source="external"))
        self.assertFalse(td.is_admissible_for_specialist(item))
        self.assertTrue(td.is_admissible_for_specialist(item, external_approved=True))
        self.assertTrue(td.is_admissible_for_specialist(td.parse_provenance(raw(source="league"))))


class DeviationTest(unittest.TestCase):
    def test_buckets(self) -> None:
        t = territory()
        self.assertEqual(td.classify_deviation(t, ("7g7f", "3c3d", "2g2f"), punished=False), "canonical")
        self.assertEqual(td.classify_deviation(t, ("7g7f", "8c8d"), punished=True), "counter")
        self.assertEqual(td.classify_deviation(t, ("7g7f", "8c8d"), punished=False), "weird")
        with self.assertRaises(ValueError):
            td.classify_deviation(t, (), punished=False)


class RecipeTest(unittest.TestCase):
    def test_self_play_recipe_and_values(self) -> None:
        recipe = td.build_recipe(territory(), GEN_CONFIG, {}, [raw(), raw(seed=7)], "2026-12-22T00:00:00Z", "internal")
        self.assertEqual(recipe.source_type, "self_play")
        self.assertEqual(recipe.dataset_id, HASH[:16])
        values = td.recipe_dataset_values(recipe)
        self.assertEqual(set(values.keys()), set(rb.DATASET_FIELDS))
        self.assertEqual(values["generation"], 0)
        self.assertEqual(values["role"], "training")
        self.assertEqual(values["search_config_hash"], HASH)

    def test_external_requires_approval(self) -> None:
        records = [raw(), raw(source="external")]
        with self.assertRaises(ValueError):
            td.build_recipe(territory(), GEN_CONFIG, {}, records, "t", "l")
        recipe = td.build_recipe(territory(), GEN_CONFIG, {}, records, "t", "l", external_approved=True)
        self.assertEqual(recipe.source_type, "external")

    def test_mismatches_and_empty_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            td.build_recipe(territory(), GEN_CONFIG, {}, [raw(territory_id="other")], "t", "l")
        with self.assertRaises(ValueError):
            td.build_recipe(territory(), {"anchor_ratio": 0.5}, {}, [raw()], "t", "l")
        with self.assertRaises(ValueError):
            td.build_recipe(territory(), GEN_CONFIG, {}, [], "t", "l")
        with self.assertRaises(ValueError):
            td.build_recipe(territory(), GEN_CONFIG, {}, [raw()], "", "l")


class RegistryRowTest(unittest.TestCase):
    def test_row_follows_field_order(self) -> None:
        recipe = td.build_recipe(territory(), GEN_CONFIG, {}, [raw()], "2026-12-22T00:00:00Z", "internal")
        row = rb.metadata_to_row(rb.DATASET_FIELDS, td.recipe_dataset_values(recipe))
        cells = row.split("\t")
        self.assertEqual(len(cells), len(rb.DATASET_FIELDS))
        self.assertEqual(cells[0], HASH[:16])
        self.assertEqual(cells[-1], "training")

    def test_row_rejects_tab_and_missing_fields(self) -> None:
        with self.assertRaises(ValueError):
            rb.metadata_to_row(("a", "b"), {"a": "x\ty", "b": "z"})
        with self.assertRaises(ValueError):
            rb.metadata_to_row(("a", "b"), {"a": "x"})

    def test_run_registry_add_reads_result_and_failures(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            ok = Path(tmp) / "ok.py"
            ok.write_text("import sys\nsys.stdin.read()\nprint('added')\n", encoding="utf-8")
            bad = Path(tmp) / "bad.py"
            bad.write_text("import sys\nsys.stderr.write('no')\nsys.exit(1)\n", encoding="utf-8")
            odd = Path(tmp) / "odd.py"
            odd.write_text("print('maybe')\n", encoding="utf-8")
            self.assertEqual(rb.run_registry_add([sys.executable, str(ok)], "dataset-add", tmp, "row"), "added")
            with self.assertRaises(rb.RegistryBridgeError):
                rb.run_registry_add([sys.executable, str(bad)], "dataset-add", tmp, "row")
            with self.assertRaises(rb.RegistryBridgeError):
                rb.run_registry_add([sys.executable, str(odd)], "dataset-add", tmp, "row")
            with self.assertRaises(ValueError):
                rb.run_registry_add([sys.executable, str(ok)], "delete", tmp, "row")


if __name__ == "__main__":
    unittest.main()
