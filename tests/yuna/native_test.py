"""SIMD カーネルの Python 側の検査（一致・backend 名・不正引数）（Issue #316、D-54）。"""

from __future__ import annotations

import os
import unittest

import numpy as np

from support import POLICY_DIM  # noqa: E402  (tests/yuna の補助)
from privileged_distill import native  # noqa: E402


class NativeTest(unittest.TestCase):
    # {
    #   "責務": {"test_dot_rows_matches_numpy": "SIMD の内積が倍精度の基準と一致することを確かめる"},
    #   "処理": ["端数を含む形で内積を比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_dot_rows_matches_numpy(self):
        rng = np.random.default_rng(0)
        p = rng.standard_normal((23, 13)).astype(np.float32)
        q = rng.standard_normal((23, 13)).astype(np.float32)
        got = native.dot_rows(p, q)
        ref = np.einsum("ij,ij->i", p.astype(np.float64), q.astype(np.float64))
        np.testing.assert_allclose(got, ref, atol=1e-4)

    # {
    #   "責務": {"test_mix_policies_matches_weighted_mean": "重み付き混合が加重平均と一致し、和が 1 を保つことを確かめる"},
    #   "処理": ["3 候補を混ぜ、基準の加重平均と比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_mix_policies_matches_weighted_mean(self):
        rng = np.random.default_rng(1)
        pols = [rng.dirichlet(np.ones(POLICY_DIM), size=4).astype(np.float32) for _ in range(3)]
        w = [1.0, 2.0, 1.0]
        got = native.mix_policies(w, pols)
        ref = sum(wi / 4.0 * p.astype(np.float64) for wi, p in zip(w, pols))
        np.testing.assert_allclose(got, ref, atol=1e-5)
        np.testing.assert_allclose(got.sum(axis=1), 1.0, atol=1e-5)

    # {
    #   "責務": {"test_invalid_inputs_rejected": "重みと形の不正を拒否することを確かめる"},
    #   "処理": ["負の重み、形の不一致を与える"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_invalid_inputs_rejected(self):
        with self.assertRaises(ValueError):
            native.mix_policies([-1.0], [np.ones((1, 2), np.float32)])
        with self.assertRaises(ValueError):
            native.dot_rows(np.ones((2, 2)), np.ones((2, 3)))

    # {
    #   "責務": {"test_backend_is_simd_when_configured": "環境変数で SIMD を指定した時、numpy へ黙って落ちないことを確かめる"},
    #   "処理": ["KADOKA_YUNA_SIMD_LIB が有れば backend が numpy でないことを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_backend_is_simd_when_configured(self):
        name = native.backend()
        self.assertIn(name, {"avx2", "scalar", "numpy"})
        if os.environ.get("KADOKA_YUNA_SIMD_LIB"):
            self.assertIn(name, {"avx2", "scalar"})


if __name__ == "__main__":
    unittest.main()
