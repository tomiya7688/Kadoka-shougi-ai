"""Mechanistic Probing / Representation Diagnostics v1 の検査（標準ライブラリの unittest のみを使う）。

合成データだけを使う。学習済みモデルや GPU は使わない。
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "mechanistic_probe"))

import mechanistic_probe as mp  # noqa: E402


# {
#   "責務": {"MechanisticProbeTest": "線形プローブと診断（世代比較・negative transfer・collapse）を合成データで確かめる"},
#   "処理": ["既知の線形関係を回復できるか確かめる", "保留評価と決定性を確かめる", "診断の境界値と不正入力を確かめる"],
#   "補足": ["期待値は既知の式（y = 2*x1 - 3*x2 + 1）から手で求める"]
# }
class MechanisticProbeTest(unittest.TestCase):
    # {
    #   "責務": {"_linear_data": "y = 2*x1 - 3*x2 + 1 の合成データと、無関係な目標を作る"},
    #   "処理": ["x1, x2 を決定的に並べる", "線形の目標と、x と無関係な目標を作る"],
    #   "戻り値": "(X, 線形の目標, 無関係な目標) のタプル",
    #   "補足": ["副作用なし"]
    # }
    @staticmethod
    def _linear_data(n: int = 40):
        X = [[float(i % 7), float((i * 3) % 11)] for i in range(n)]
        linear = [2.0 * r[0] - 3.0 * r[1] + 1.0 for r in X]
        unrelated = [float((i * 37) % 13) for i in range(n)]
        return X, linear, unrelated

    def test_fit_ridge_recovers_linear_weights(self) -> None:
        X, y, _ = self._linear_data()
        model = mp.fit_ridge(X, y, alpha=1e-9)
        self.assertAlmostEqual(model["weights"][0], 2.0, places=5)
        self.assertAlmostEqual(model["weights"][1], -3.0, places=5)
        self.assertAlmostEqual(model["bias"], 1.0, places=5)

    def test_evaluate_probe_linear_gives_r2_one(self) -> None:
        X, y, _ = self._linear_data()
        result = mp.evaluate_probe(X, y, "mobility", n_test=10, alpha=1e-9, seed=3)
        self.assertAlmostEqual(result["r2"], 1.0, places=6)
        self.assertEqual(result["n_train"], 30)
        self.assertEqual(result["n_test"], 10)
        self.assertIs(result["used_for_correctness"], False)

    def test_unrelated_target_gives_low_r2(self) -> None:
        X, _, unrelated = self._linear_data()
        result = mp.evaluate_probe(X, unrelated, "holes", n_test=10, alpha=1.0, seed=3)
        self.assertLess(result["r2"], 0.5)

    def test_permutation_is_valid_and_deterministic(self) -> None:
        perm = mp.seeded_permutation(25, seed=7)
        self.assertEqual(sorted(perm), list(range(25)))
        self.assertEqual(perm, mp.seeded_permutation(25, seed=7))
        self.assertNotEqual(perm, mp.seeded_permutation(25, seed=8))

    def test_probe_report_is_deterministic_and_sorted(self) -> None:
        X, y, unrelated = self._linear_data()
        targets = {"risk": unrelated, "king_safety": y}
        first = mp.probe_report(X, targets, n_test=10, alpha=1e-9, seed=5)
        second = mp.probe_report(X, targets, n_test=10, alpha=1e-9, seed=5)
        self.assertEqual(first, second)
        self.assertEqual(list(first["probes"]), ["king_safety", "risk"])
        self.assertIs(first["used_for_correctness"], False)

    def test_generation_delta_and_negative_transfer(self) -> None:
        X, y, unrelated = self._linear_data()
        old = mp.probe_report(X, {"mobility": unrelated}, n_test=10, alpha=1.0, seed=2)
        new = mp.probe_report(X, {"mobility": y}, n_test=10, alpha=1e-9, seed=2)
        delta = mp.generation_delta(old, new)
        self.assertAlmostEqual(delta["mobility"]["delta"], new["probes"]["mobility"]["r2"] - old["probes"]["mobility"]["r2"])
        # 世代間で R^2 が下がった場合は negative transfer の候補として返す
        flagged = mp.negative_transfer(new, old, tolerance=0.1)
        self.assertEqual([f["concept"] for f in flagged], ["mobility"])
        self.assertEqual(mp.negative_transfer(old, new, tolerance=0.1), [])

    def test_generation_delta_rejects_mismatched_concepts(self) -> None:
        X, y, _ = self._linear_data()
        a = mp.probe_report(X, {"mobility": y}, n_test=10, alpha=1e-9)
        b = mp.probe_report(X, {"risk": y}, n_test=10, alpha=1e-9)
        with self.assertRaises(ValueError):
            mp.generation_delta(a, b)

    def test_feature_collapse_detects_dead_and_redundant_dims(self) -> None:
        X = [[float(i), 5.0, float(i) * 2.0] for i in range(10)]
        result = mp.feature_collapse(X, dead_ratio=0.5, redundancy=0.95)
        self.assertEqual(result["dead_dims"], 1)
        self.assertAlmostEqual(result["redundancy"], 1.0, places=9)
        self.assertTrue(result["collapsed"])

    def test_feature_collapse_healthy_matrix(self) -> None:
        X = [[float(i % 2), float(i % 3), float((i * i) % 5)] for i in range(30)]
        result = mp.feature_collapse(X, dead_ratio=0.5, redundancy=0.95)
        self.assertEqual(result["dead_dims"], 0)
        self.assertFalse(result["collapsed"])

    def test_invalid_inputs_raise(self) -> None:
        X, y, _ = self._linear_data(10)
        with self.assertRaises(ValueError):
            mp.fit_ridge(X, y, alpha=0.0)
        with self.assertRaises(ValueError):
            mp.fit_ridge([[1.0], [1.0, 2.0]], [0.0, 1.0])
        with self.assertRaises(ValueError):
            mp.fit_ridge([[True], [False]], [0.0, 1.0])
        with self.assertRaises(ValueError):
            mp.evaluate_probe(X, y, "mobility", n_test=9)
        with self.assertRaises(ValueError):
            mp.evaluate_probe(X, y, "mobility", n_test=0)
        with self.assertRaises(ValueError):
            mp.probe_report(X, {}, n_test=2)
        with self.assertRaises(ValueError):
            mp.negative_transfer({"probes": {}}, {"probes": {}}, tolerance=-0.1)
        with self.assertRaises(ValueError):
            mp.seeded_permutation(0, 1)
        with self.assertRaises(ValueError):
            mp.predict(mp.fit_ridge(X, y), [[1.0, 2.0, 3.0]])

    def test_nan_input_rejected(self) -> None:
        with self.assertRaises(ValueError):
            mp.fit_ridge([[float("nan")], [1.0]], [0.0, 1.0])


if __name__ == "__main__":
    unittest.main()
