"""calibration.py の校正指標を検査する unittest。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

# tools/hirumae_houkiboshi を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

from calibration import (  # noqa: E402
    CalibrationError,
    brier_score,
    expected_calibration_error,
    log_loss,
    pinball_loss,
    quantile_coverage,
)


class ScoreTest(unittest.TestCase):
    def test_perfect_prediction_has_zero_brier(self) -> None:
        self.assertEqual(brier_score([1.0, 0.0, 0.5], [1.0, 0.0, 0.5]), 0.0)

    def test_brier_known_value(self) -> None:
        # (0.8 - 1)^2 = 0.04、(0.3 - 0)^2 = 0.09、平均 0.065。
        self.assertAlmostEqual(brier_score([0.8, 0.3], [1.0, 0.0]), 0.065)

    def test_log_loss_is_finite_for_extreme_predictions(self) -> None:
        value = log_loss([0.0, 1.0], [1.0, 0.0])
        self.assertTrue(math.isfinite(value))
        self.assertGreater(value, 0.0)

    def test_rejects_invalid_pairs(self) -> None:
        with self.assertRaises(CalibrationError):
            brier_score([0.5], [0.3])
        with self.assertRaises(CalibrationError):
            brier_score([1.5], [1.0])
        with self.assertRaises(CalibrationError):
            brier_score([0.5, 0.5], [1.0])


class EceTest(unittest.TestCase):
    def test_well_calibrated_bin_has_zero_error(self) -> None:
        # 予測 0.5 の 2 件のうち 1 件が勝ち、1 件が負け。平均も 0.5 なので誤差は 0。
        self.assertAlmostEqual(expected_calibration_error([0.5, 0.5], [1.0, 0.0], bins=10), 0.0)

    def test_overconfident_predictions_have_error(self) -> None:
        # 予測 0.9 を 2 件とも負けにした場合、誤差は |0.9 - 0| = 0.9。
        self.assertAlmostEqual(expected_calibration_error([0.9, 0.9], [0.0, 0.0], bins=10), 0.9)

    def test_probability_one_goes_to_last_bin(self) -> None:
        self.assertAlmostEqual(expected_calibration_error([1.0], [1.0], bins=4), 0.0)

    def test_rejects_zero_bins(self) -> None:
        with self.assertRaises(CalibrationError):
            expected_calibration_error([0.5], [1.0], bins=0)


class QuantileCoverageTest(unittest.TestCase):
    def test_coverage_matches_level_for_constructed_data(self) -> None:
        levels = (0.25, 0.75)
        predicted = [(0.0, 1.0), (0.0, 1.0), (0.0, 1.0), (0.0, 1.0)]
        actuals = [0.0, 0.5, 0.5, 2.0]
        result = quantile_coverage(levels, predicted, actuals)
        # 水準 0.25: 実際の値が 0.0 以下は 1 件（0.25）。水準 0.75: 1.0 以下は 3 件（0.75）。
        self.assertAlmostEqual(result[0.25]["coverage"], 0.25)
        self.assertAlmostEqual(result[0.75]["coverage"], 0.75)
        self.assertAlmostEqual(result[0.75]["error"], 0.0)

    def test_rejects_wrong_number_of_quantiles(self) -> None:
        with self.assertRaises(CalibrationError):
            quantile_coverage((0.1, 0.9), [(0.0,)], [0.0])


class PinballTest(unittest.TestCase):
    def test_pinball_is_asymmetric(self) -> None:
        # 水準 0.9 で予測が低すぎると、高すぎる場合より重く罰する。
        self.assertAlmostEqual(pinball_loss(0.9, 0.0, 1.0), 0.9)
        self.assertAlmostEqual(pinball_loss(0.9, 1.0, 0.0), 0.1)
        self.assertEqual(pinball_loss(0.5, 0.3, 0.3), 0.0)


if __name__ == "__main__":
    unittest.main()
