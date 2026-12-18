"""manifest.py と benchmark.py の検査、版の分離、表現の比較を検査する unittest。"""

from __future__ import annotations

import copy
import sys
import unittest
from pathlib import Path

# tools/hirumae_houkiboshi を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

from benchmark import (  # noqa: E402
    BenchmarkError,
    benchmark_representations,
    make_synthetic_outcomes,
    wilson_interval,
)
from manifest import (  # noqa: E402
    MANIFEST_PATH,
    ManifestError,
    load_manifest,
    validate_checkpoint_record,
    validate_manifest,
)


class ManifestTest(unittest.TestCase):
    def test_repository_manifest_is_valid(self) -> None:
        manifest = load_manifest(MANIFEST_PATH)
        self.assertEqual(manifest["id"], "hirumae-houkiboshi")
        self.assertEqual(manifest["name"], "真昼のほうき星")
        self.assertEqual(manifest["issue"], 308)

    def test_missing_key_is_rejected(self) -> None:
        data = load_manifest(MANIFEST_PATH)
        broken = copy.deepcopy(data)
        del broken["model_version"]
        with self.assertRaises(ManifestError):
            validate_manifest(broken)

    def test_official_and_generic_presets_must_not_overlap(self) -> None:
        data = copy.deepcopy(load_manifest(MANIFEST_PATH))
        data["generic_presets"].append("ev")
        with self.assertRaises(ManifestError):
            validate_manifest(data)

    def test_unknown_official_preset_is_rejected(self) -> None:
        data = copy.deepcopy(load_manifest(MANIFEST_PATH))
        data["official_presets"].append("default")
        with self.assertRaises(ManifestError):
            validate_manifest(data)

    def test_checkpoint_needs_separate_versions(self) -> None:
        self.assertTrue(
            validate_checkpoint_record({"model_version": "m1", "calibration_version": "c1"})
        )
        with self.assertRaises(ManifestError):
            validate_checkpoint_record({"model_version": "m1"})
        with self.assertRaises(ManifestError):
            validate_checkpoint_record({"model_version": "same", "calibration_version": "same"})


class BenchmarkTest(unittest.TestCase):
    def test_synthetic_outcomes_are_deterministic_and_in_range(self) -> None:
        first = make_synthetic_outcomes(seed=7, count=40)
        second = make_synthetic_outcomes(seed=7, count=40)
        self.assertEqual(first, second)
        self.assertTrue(all(-1.0 <= value <= 1.0 for value in first))
        with self.assertRaises(BenchmarkError):
            make_synthetic_outcomes(seed=7, count=0)

    def test_benchmark_reports_both_representations(self) -> None:
        train = make_synthetic_outcomes(seed=1, count=400)
        test = make_synthetic_outcomes(seed=2, count=200)
        scores = benchmark_representations(train, test)
        self.assertEqual(set(scores), {"categorical", "quantile"})
        for values in scores.values():
            self.assertGreaterEqual(values["mean_pinball_loss"], 0.0)
            self.assertGreaterEqual(values["expected_value_abs_error_per_outcome"], 0.0)

    def test_wilson_interval_bounds(self) -> None:
        low, high = wilson_interval(50, 100)
        self.assertLess(low, 0.5)
        self.assertGreater(high, 0.5)
        self.assertGreaterEqual(low, 0.0)
        self.assertLessEqual(high, 1.0)
        with self.assertRaises(BenchmarkError):
            wilson_interval(101, 100)


if __name__ == "__main__":
    unittest.main()
