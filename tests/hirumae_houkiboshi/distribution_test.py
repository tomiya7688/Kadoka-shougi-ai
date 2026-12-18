"""distribution.py の分布表現と危険度指標を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/hirumae_houkiboshi を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

from distribution import (  # noqa: E402
    CategoricalDistribution,
    DistributionError,
    QuantileDistribution,
    risk_metrics,
)


class CategoricalDistributionTest(unittest.TestCase):
    def setUp(self) -> None:
        # 勝ち 0.2、引き分け 0.6、負け 0.2 の対称な分布（平均 0）。
        self.symmetric = CategoricalDistribution((-1.0, 0.0, 1.0), (0.2, 0.6, 0.2))

    def test_mean_and_variance(self) -> None:
        self.assertAlmostEqual(self.symmetric.mean(), 0.0)
        self.assertAlmostEqual(self.symmetric.variance(), 0.4)

    def test_quantile_and_cvar(self) -> None:
        self.assertEqual(self.symmetric.quantile(0.1), -1.0)
        self.assertEqual(self.symmetric.quantile(0.5), 0.0)
        # 下側 0.2 の質量は全て -1 なので CVaR は -1。
        self.assertAlmostEqual(self.symmetric.cvar(0.2), -1.0)
        # 下側 0.4 は -1 が 0.2、0 が 0.2 なので平均は -0.5。
        self.assertAlmostEqual(self.symmetric.cvar(0.4), -0.5)

    def test_threshold_probabilities(self) -> None:
        self.assertAlmostEqual(self.symmetric.prob_above(0.5), 0.2)
        self.assertAlmostEqual(self.symmetric.prob_below(0.0), 0.2)

    def test_entropy_is_nonnegative_and_zero_for_point_mass(self) -> None:
        self.assertGreater(self.symmetric.entropy(), 0.0)
        self.assertEqual(CategoricalDistribution((0.5,), (1.0,)).entropy(), 0.0)

    def test_flipped_negates_mean(self) -> None:
        skewed = CategoricalDistribution((-0.5, 0.5), (0.25, 0.75))
        self.assertAlmostEqual(skewed.flipped().mean(), -skewed.mean())

    def test_rejects_invalid_inputs(self) -> None:
        with self.assertRaises(DistributionError):
            CategoricalDistribution((-1.0, 1.0), (0.5, 0.6))
        with self.assertRaises(DistributionError):
            CategoricalDistribution((1.0, -1.0), (0.5, 0.5))
        with self.assertRaises(DistributionError):
            CategoricalDistribution((0.0,), (-0.0, 1.0))
        with self.assertRaises(DistributionError):
            CategoricalDistribution((), ())
        with self.assertRaises(DistributionError):
            self.symmetric.quantile(1.5)
        with self.assertRaises(DistributionError):
            self.symmetric.cvar(0.0)


class QuantileDistributionTest(unittest.TestCase):
    def test_mean_quantile_and_flip(self) -> None:
        dist = QuantileDistribution((-0.5, 0.0, 0.5, 1.0))
        self.assertAlmostEqual(dist.mean(), 0.25)
        self.assertEqual(dist.quantile(0.0), -0.5)
        self.assertEqual(dist.quantile(1.0), 1.0)
        self.assertAlmostEqual(dist.quantile(0.5), 0.25)
        self.assertAlmostEqual(dist.flipped().mean(), -0.25)
        self.assertEqual(dist.flipped().values, (-1.0, -0.5, 0.0, 0.5))

    def test_entropy_is_undefined(self) -> None:
        self.assertIsNone(QuantileDistribution((0.0, 0.5)).entropy())

    def test_rejects_decreasing_values(self) -> None:
        with self.assertRaises(DistributionError):
            QuantileDistribution((0.5, 0.0))
        with self.assertRaises(DistributionError):
            QuantileDistribution(())


class SameMeanDifferentRiskTest(unittest.TestCase):
    """同じ平均でも、安定・大崩れ・大逆転を区別できることを確かめる。"""

    def test_same_mean_but_different_tails(self) -> None:
        # 両方の平均は 0.25。stable は 0 か 0.5、collapse は -0.5 か 1.0 になる。
        stable = CategoricalDistribution((0.0, 0.5), (0.5, 0.5))
        collapse = CategoricalDistribution((-0.5, 1.0), (0.5, 0.5))
        self.assertAlmostEqual(stable.mean(), collapse.mean())
        stable_metrics = risk_metrics(stable)
        collapse_metrics = risk_metrics(collapse)
        self.assertGreater(stable_metrics["cvar"], collapse_metrics["cvar"])
        self.assertGreater(collapse_metrics["variance"], stable_metrics["variance"])


class RiskMetricsTest(unittest.TestCase):
    def test_all_keys_present_for_both_representations(self) -> None:
        categorical = CategoricalDistribution((-1.0, 0.0, 1.0), (0.1, 0.4, 0.5))
        quantile = QuantileDistribution((-1.0, 0.0, 0.5, 1.0))
        expected_keys = {
            "expected_value",
            "win_probability",
            "comeback_probability",
            "downside_probability",
            "tail_risk",
            "variance",
            "cvar",
            "lower_quantile",
            "upper_quantile",
            "entropy",
        }
        self.assertEqual(set(risk_metrics(categorical)), expected_keys)
        self.assertEqual(set(risk_metrics(quantile)), expected_keys)
        self.assertIsNone(risk_metrics(quantile)["entropy"])


if __name__ == "__main__":
    unittest.main()
