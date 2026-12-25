"""Mechanistic Probing 契約の合成データ試験（Issue #289）。

実行: python3 -m unittest tests/mechanistic_probe_test.py -v
既知の線形関係を持つ合成データだけを使い、実データや閾値は使いません。
"""

import importlib.util
import math
import os
import sys
import unittest

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_SPEC = importlib.util.spec_from_file_location(
    "probe_contract", os.path.join(_ROOT, "tools", "mechanistic_probe", "probe_contract.py")
)
probe = importlib.util.module_from_spec(_SPEC)
sys.modules["probe_contract"] = probe
_SPEC.loader.exec_module(probe)


def _synthetic(n: int, seed_step: int):
    # 決定的な合成データ。目的変数は 2.0 + 3.0*x0 - 1.5*x1 で与える
    rows = []
    targets = []
    for i in range(n):
        x0 = ((i * 7 + seed_step) % 11) / 10.0
        x1 = ((i * 5 + seed_step * 3) % 13) / 10.0
        rows.append([x0, x1])
        targets.append(2.0 + 3.0 * x0 - 1.5 * x1)
    return rows, targets


class FitLinearProbeTest(unittest.TestCase):
    def test_recovers_known_linear_relation(self):
        xtr, ytr = _synthetic(40, 0)
        xte, yte = _synthetic(15, 4)
        result = probe.fit_linear_probe("mobility", "gen-1", xtr, ytr, xte, yte, ridge=0.0)
        self.assertAlmostEqual(result.bias, 2.0, places=6)
        self.assertAlmostEqual(result.weights[0], 3.0, places=6)
        self.assertAlmostEqual(result.weights[1], -1.5, places=6)
        self.assertAlmostEqual(result.r2_train, 1.0, places=6)
        self.assertAlmostEqual(result.r2_test, 1.0, places=6)
        self.assertEqual(result.n_train, 40)
        self.assertEqual(result.n_test, 15)

    def test_constant_target_gives_undefined_r2(self):
        xtr, _ = _synthetic(10, 0)
        ytr = [0.5] * 10
        xte, _ = _synthetic(5, 2)
        yte = [0.5] * 5
        result = probe.fit_linear_probe("holes", "gen-1", xtr, ytr, xte, yte, ridge=0.0)
        self.assertIsNone(result.r2_test)
        self.assertIsNone(result.r2_train)

    def test_rejects_invalid_inputs(self):
        xtr, ytr = _synthetic(10, 0)
        xte, yte = _synthetic(4, 1)
        bad_cases = [
            ([], [], xte, yte, 0.0),
            (xtr, ytr[:-1], xte, yte, 0.0),
            (xtr, ytr, [[1.0]], [1.0], 0.0),
            ([[math.nan, 0.0]] + xtr[1:], ytr, xte, yte, 0.0),
            (xtr, ytr, xte, yte, -1.0),
            (xtr, ytr, xte, yte, math.inf),
        ]
        for ftr, ttr, fte, tte, ridge in bad_cases:
            with self.subTest(ridge=ridge, n=len(ftr)):
                with self.assertRaises(ValueError):
                    probe.fit_linear_probe("c", "g", ftr, ttr, fte, tte, ridge=ridge)

    def test_singular_without_ridge_is_rejected_and_ridge_fixes_it(self):
        # 2列が同一の特徴量は正規方程式が特異になる
        rows = [[float(i), float(i)] for i in range(8)]
        targets = [float(i) for i in range(8)]
        with self.assertRaises(ValueError):
            probe.fit_linear_probe("c", "g", rows, targets, rows, targets, ridge=0.0)
        result = probe.fit_linear_probe("c", "g", rows, targets, rows, targets, ridge=0.1)
        self.assertTrue(math.isfinite(result.r2_test))


class CompareGenerationsTest(unittest.TestCase):
    def _result(self, concept, generation, r2):
        return probe.ProbeResult(concept, generation, [0.0], 0.0, None, r2, 1, 1)

    def test_difference_is_newer_minus_older(self):
        older = [self._result("mobility", "g1", 0.5), self._result("risk", "g1", 0.2)]
        newer = [self._result("mobility", "g2", 0.7), self._result("king_safety", "g2", 0.1)]
        diff = probe.compare_generations(older, newer)
        self.assertEqual(set(diff), {"mobility"})
        self.assertAlmostEqual(diff["mobility"], 0.2, places=12)

    def test_undefined_r2_propagates_as_none(self):
        older = [self._result("holes", "g1", None)]
        newer = [self._result("holes", "g2", 0.3)]
        self.assertEqual(probe.compare_generations(older, newer), {"holes": None})

    def test_duplicate_concept_is_rejected(self):
        dup = [self._result("mobility", "g1", 0.1), self._result("mobility", "g1", 0.2)]
        with self.assertRaises(ValueError):
            probe.compare_generations(dup, [])


if __name__ == "__main__":
    unittest.main()
