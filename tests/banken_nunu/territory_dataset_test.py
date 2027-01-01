"""番犬ヌーヌーの Territory Dataset の Recipe と provenance の検査（標準ライブラリの unittest のみを使う、#511）。"""

from __future__ import annotations

import hashlib
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import external_approval as ea  # noqa: E402
import territory_dataset as td  # noqa: E402

# 生成設定と学習設定の例（期待値の計算に使うので、値は変えない）。
GENERATION = {"seed_base": 7, "anchor_share": 0.7}
TRAINING = {"epochs": 1}


# {
#   "責務": {"TerritoryDatasetTest": "provenance・逸脱の分類・Recipe の検査を行う"},
#   "処理": [
#     "provenance の必須キーと形式の検査を確かめる",
#     "採用の可否と逸脱の分類を確かめる",
#     "Recipe の構成の検査を確かめる"
#   ],
#   "補足": ["期待値は手計算か、直接の計算式（sha256 など）で書く"]
# }
class TerritoryDatasetTest(unittest.TestCase):
    # {
    #   "責務": {"_territory": "試験用の縄張りを作る"},
    #   "戻り値": "OpeningTerritory（許される変化は a→x の 1 本）"
    # }
    @staticmethod
    def _territory() -> bt.OpeningTerritory:
        return bt.OpeningTerritory(
            territory_id="T1",
            game_id="shogi",
            ruleset="standard",
            canonical_routes=(("a", "b"),),
            anchor_positions=("P1",),
            allowed_variations=(("a", "x"),),
            max_opening_ply=4,
        )

    # {
    #   "責務": {"_raw": "有効な provenance の辞書を作り、一部のキーだけ上書きする"},
    #   "引数": {"overrides": "上書きするキーと値"},
    #   "戻り値": "出所タグの辞書（config_hash は GENERATION の hash）"
    # }
    @staticmethod
    def _raw(**overrides: object) -> dict[str, object]:
        raw: dict[str, object] = {
            "territory_id": "T1",
            "anchor_id": "P1",
            "route_id": "R1",
            "generation": 0,
            "opponent": "opp-01",
            "source": "self",
            "deviation_ply": -1,
            "territory_state_at_start": "IN_TERRITORY",
            "familiarity": 0.9,
            "seed": 1,
            "config_hash": td.config_hash(GENERATION),
        }
        raw.update(overrides)
        return raw

    # {
    #   "責務": {"_approval": "正しい外部データの承認の値を作る"},
    #   "戻り値": "ExternalApproval"
    # }
    @staticmethod
    def _approval() -> ea.ExternalApproval:
        return ea.ExternalApproval(approver_id="reviewer-01", approved_at="2026-12-23T10:00:00+09:00")

    def test_valid_provenance_is_parsed_and_round_trips(self) -> None:
        parsed = td.parse_provenance(self._raw())
        self.assertEqual(parsed.territory_id, "T1")
        self.assertEqual(parsed.deviation_ply, -1)
        self.assertEqual(list(td.provenance_to_dict(parsed).keys()), list(td.PROVENANCE_KEYS))
        self.assertEqual(td.parse_provenance(td.provenance_to_dict(parsed)), parsed)

    def test_anchor_id_may_be_empty_for_full_game_generation(self) -> None:
        parsed = td.parse_provenance(self._raw(anchor_id=""))
        self.assertEqual(parsed.anchor_id, "")

    def test_missing_or_extra_keys_are_rejected(self) -> None:
        missing = self._raw()
        del missing["seed"]
        extra = self._raw(note="x")
        for bad in (missing, extra):
            with self.subTest(keys=sorted(bad.keys())):
                with self.assertRaises(ValueError):
                    td.parse_provenance(bad)

    def test_invalid_values_are_rejected(self) -> None:
        cases = {
            "source": self._raw(source="unknown"),
            "state": self._raw(territory_state_at_start="CORE"),
            "familiarity_high": self._raw(familiarity=1.5),
            "familiarity_nan": self._raw(familiarity=float("nan")),
            "familiarity_bool": self._raw(familiarity=True),
            "seed_too_big": self._raw(seed=1 << 63),
            "seed_negative": self._raw(seed=-1),
            "deviation_ply_below_minus_one": self._raw(deviation_ply=-2),
            "generation_negative": self._raw(generation=-1),
            "config_hash_upper": self._raw(config_hash=td.config_hash(GENERATION).upper()),
            "config_hash_short": self._raw(config_hash="abc"),
            "empty_territory_id": self._raw(territory_id=""),
        }
        for name, raw in cases.items():
            with self.subTest(case=name):
                with self.assertRaises(ValueError):
                    td.parse_provenance(raw)

    def test_self_and_league_are_admissible_without_approval(self) -> None:
        self.assertTrue(td.is_admissible_for_specialist(td.parse_provenance(self._raw(source="self"))))
        self.assertTrue(td.is_admissible_for_specialist(td.parse_provenance(self._raw(source="league"))))

    def test_external_needs_approval(self) -> None:
        external = td.parse_provenance(self._raw(source="external"))
        self.assertFalse(td.is_admissible_for_specialist(external))
        self.assertTrue(td.is_admissible_for_specialist(external, self._approval()))
        with self.assertRaises(ValueError):
            td.is_admissible_for_specialist(external, "reviewer-01")  # type: ignore[arg-type]

    def test_deviation_bucket_is_canonical_counter_or_weird(self) -> None:
        territory = self._territory()
        self.assertEqual(td.classify_deviation(territory, ["a"], punished=False), "canonical")
        self.assertEqual(td.classify_deviation(territory, ["a", "x"], punished=True), "canonical")
        self.assertEqual(td.classify_deviation(territory, ["a", "y"], punished=True), "counter")
        self.assertEqual(td.classify_deviation(territory, ["a", "y"], punished=False), "weird")
        with self.assertRaises(ValueError):
            td.classify_deviation(territory, [], punished=False)

    def test_config_hash_is_sha256_of_sorted_compact_json(self) -> None:
        expected = hashlib.sha256('{"a":1,"b":"x"}'.encode("utf-8")).hexdigest()
        self.assertEqual(td.config_hash({"b": "x", "a": 1}), expected)
        with self.assertRaises(ValueError):
            td.config_hash({"bad": float("nan")})

    def test_self_play_recipe_uses_first_16_digits_as_dataset_id(self) -> None:
        recipe = td.build_recipe(
            self._territory(),
            GENERATION,
            TRAINING,
            [self._raw(), self._raw(seed=2, source="league")],
            created_at="2026-12-25T00:00:00+00:00",
            license="internal-use",
        )
        self.assertEqual(recipe.source_type, "self_play")
        self.assertEqual(len(recipe.records), 2)
        self.assertEqual(td.DATASET_ID_LENGTH, 16)
        self.assertEqual(recipe.dataset_id, td.config_hash(GENERATION)[:16])
        self.assertEqual(recipe.training_config_hash, td.config_hash(TRAINING))

    def test_external_recipe_requires_approval(self) -> None:
        raw_external = [self._raw(source="external")]
        with self.assertRaises(ValueError):
            td.build_recipe(
                self._territory(),
                GENERATION,
                TRAINING,
                raw_external,
                created_at="2026-12-25T00:00:00+00:00",
                license="internal-use",
            )
        recipe = td.build_recipe(
            self._territory(),
            GENERATION,
            TRAINING,
            raw_external,
            created_at="2026-12-25T00:00:00+00:00",
            license="internal-use",
            approval=self._approval(),
        )
        self.assertEqual(recipe.source_type, "external")
        self.assertEqual(recipe.approval, self._approval())

    def test_recipe_rejects_other_territory_or_other_config(self) -> None:
        territory = self._territory()
        common = {"created_at": "2026-12-25T00:00:00+00:00", "license": "internal-use"}
        with self.assertRaises(ValueError):
            td.build_recipe(territory, GENERATION, TRAINING, [self._raw(territory_id="T2")], **common)
        other_config = self._raw(config_hash=td.config_hash({"seed_base": 8}))
        with self.assertRaises(ValueError):
            td.build_recipe(territory, GENERATION, TRAINING, [other_config], **common)

    def test_recipe_rejects_empty_records_and_empty_license(self) -> None:
        territory = self._territory()
        with self.assertRaises(ValueError):
            td.build_recipe(
                territory, GENERATION, TRAINING, [], created_at="2026-12-25T00:00:00+00:00", license="internal-use"
            )
        with self.assertRaises(ValueError):
            td.build_recipe(territory, GENERATION, TRAINING, [self._raw()], created_at="", license="internal-use")

    def test_direct_recipe_with_wrong_source_type_is_rejected(self) -> None:
        provenance = td.parse_provenance(self._raw(source="external"))
        with self.assertRaises(ValueError):
            td.TerritoryRecipe(
                territory_id="T1",
                game_id="shogi",
                ruleset="standard",
                generation_config_hash=td.config_hash(GENERATION),
                training_config_hash=td.config_hash(TRAINING),
                source_type="self_play",
                records=(provenance,),
                created_at="2026-12-25T00:00:00+00:00",
                license="internal-use",
                approval=self._approval(),
            )


if __name__ == "__main__":
    unittest.main()
