"""番犬ヌーヌーの SpecialistModel の学習の準備（分割 5）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bnt  # noqa: E402
import specialist as sp  # noqa: E402
import territory_dataset as td  # noqa: E402

GEN_CONFIG = {"anchor_ratio": 0.7, "total_games": 10, "base_seed": 1}


def make_recipe() -> td.TerritoryRecipe:
    territory = bnt.OpeningTerritory(
        territory_id="t1",
        game_id="shogi",
        ruleset="standard",
        canonical_routes=(("7g7f",),),
        anchor_positions=("anchor_a",),
        allowed_variations=(),
        max_opening_ply=4,
    )
    raw = {
        "territory_id": "t1",
        "anchor_id": "anchor_a",
        "route_id": "r1",
        "generation": 0,
        "opponent": "league_a",
        "source": "league",
        "deviation_ply": -1,
        "territory_state_at_start": "ROUTE",
        "familiarity": 0.5,
        "seed": 3,
        "config_hash": td.config_hash(GEN_CONFIG),
    }
    return td.build_recipe(territory, GEN_CONFIG, {}, [raw], "2026-12-22T00:00:00Z", "internal")


def trace(bucket: str, positions: tuple[str, ...] = ("p1", "p2")) -> sp.GameTrace:
    provenance = make_recipe().records[0]
    return sp.GameTrace(provenance=provenance, positions=positions, bucket=bucket)


class ConfigTest(unittest.TestCase):
    def test_invalid_values_are_rejected(self) -> None:
        for bad in (
            {"learning_rate": 0.0},
            {"learning_rate": float("inf")},
            {"epochs": 0},
            {"batch_size": 0},
            {"counter_weight": -1.0},
        ):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    sp.SpecialistConfig(**bad)

    def test_weight_lookup(self) -> None:
        config = sp.SpecialistConfig()
        self.assertEqual(config.weight_of("counter"), config.counter_weight)
        with self.assertRaises(ValueError):
            config.weight_of("unknown")


class SamplesTest(unittest.TestCase):
    def test_weights_follow_bucket_and_keep_order(self) -> None:
        config = sp.SpecialistConfig()
        samples = sp.build_training_samples([trace("counter"), trace("route", ("q1",))], config)
        self.assertEqual([s.position_id for s in samples], ["p1", "p2", "q1"])
        self.assertEqual(samples[0].weight, config.counter_weight)
        self.assertEqual(samples[2].weight, config.route_weight)

    def test_bad_traces_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            sp.build_training_samples([trace("unknown")], sp.SpecialistConfig())
        with self.assertRaises(ValueError):
            sp.build_training_samples([trace("route", ())], sp.SpecialistConfig())


class TrainTest(unittest.TestCase):
    def test_trainer_artifact_is_hashed(self) -> None:
        recipe = make_recipe()
        config = sp.SpecialistConfig()
        samples = sp.build_training_samples([trace("route")], config)

        def trainer(items, settings, path: Path) -> None:
            path.write_text(f"weights:{len(items)}", encoding="utf-8")

        with tempfile.TemporaryDirectory() as tmp:
            artifact = Path(tmp) / "specialist.bin"
            model = sp.train_specialist(recipe, samples, config, trainer, artifact)
            self.assertEqual(model.sample_count, 2)
            self.assertEqual(model.dataset_id, recipe.dataset_id)
            self.assertEqual(len(model.artifact_sha256), 64)
            self.assertEqual(len(model.config_hash), 64)

    def test_empty_samples_and_missing_artifact_fail(self) -> None:
        recipe = make_recipe()
        config = sp.SpecialistConfig()
        with tempfile.TemporaryDirectory() as tmp:
            artifact = Path(tmp) / "specialist.bin"
            with self.assertRaises(ValueError):
                sp.train_specialist(recipe, [], config, lambda *a: None, artifact)
            samples = sp.build_training_samples([trace("route")], config)
            with self.assertRaises(RuntimeError):
                sp.train_specialist(recipe, samples, config, lambda *a: None, artifact)


class TuneTest(unittest.TestCase):
    def test_weights_move_by_league_result_and_stay_in_bounds(self) -> None:
        config = sp.SpecialistConfig()
        tuned = sp.tune_bucket_weights(config, {"counter": (9, 10), "weird": (1, 10), "route": (0, 0)})
        self.assertAlmostEqual(tuned.counter_weight, config.counter_weight + sp.BUCKET_WEIGHT_STEP)
        self.assertAlmostEqual(tuned.weird_weight, config.weird_weight - sp.BUCKET_WEIGHT_STEP)
        self.assertEqual(tuned.route_weight, config.route_weight)
        # 入力は変えない
        self.assertEqual(config.counter_weight, 2.0)
        low = sp.tune_bucket_weights(config, {"weird": (0, 100)}, step=10.0, bounds=(0.1, 4.0))
        self.assertEqual(low.weird_weight, 0.1)

    def test_invalid_tuning_inputs_are_rejected(self) -> None:
        config = sp.SpecialistConfig()
        with self.assertRaises(ValueError):
            sp.tune_bucket_weights(config, {"counter": (3, 2)})
        with self.assertRaises(ValueError):
            sp.tune_bucket_weights(config, {"other": (1, 2)})
        with self.assertRaises(ValueError):
            sp.tune_bucket_weights(config, {"counter": (1, 2)}, step=0.0)


if __name__ == "__main__":
    unittest.main()
