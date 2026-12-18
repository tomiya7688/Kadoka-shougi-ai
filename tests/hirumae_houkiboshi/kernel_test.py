"""分布 Value の推論カーネル（AVX2 の SIMD 版）が、スカラー版・numpy と一致することを検査する unittest。

共有ライブラリは環境変数 KADOKA_HIRUMAE_KERNEL で渡す（無ければ skip）。
"""

from __future__ import annotations

import ctypes
import sys
import unittest
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

import native_kernel  # noqa: E402
from learner import load_checkpoint  # noqa: E402

LIB = native_kernel.load_kernel()
CHECKPOINT = REPO_ROOT / "tools" / "hirumae_houkiboshi" / "checkpoints" / "distvalue-linear-v1-b6a6fcddf706.json"


# {
#   "責務": {"reference": "numpy だけで標準化・線形写像・softmax を計算する基準"},
#   "引数": {"x": "特徴量", "mean": "平均", "scale": "標準偏差", "w": "重み", "b": "バイアス"},
#   "戻り値": {"probs": "確率の行列"}
# }
def reference(x, mean, scale, w, b):
    logits = ((x - mean) / scale) @ w.T + b
    logits = logits - logits.max(axis=1, keepdims=True)
    e = np.exp(logits)
    return e / e.sum(axis=1, keepdims=True)


# {
#   "責務": {"KernelTests": "カーネルのスカラー版・AVX2 版・振り分けの一致と範囲外の拒否を検査する"},
#   "副作用": "なし"
# }
@unittest.skipIf(LIB is None, "KADOKA_HIRUMAE_KERNEL が未設定のため skip")
class KernelTests(unittest.TestCase):
    def test_variants_match_numpy_for_many_shapes(self) -> None:
        rng = np.random.default_rng(1)
        for dim, classes in ((32, 9), (7, 5), (13, 3), (4, 2), (1, 2), (33, 9)):
            for n in (0, 1, 5, 64):
                x = rng.normal(size=(n, dim))
                mean, scale = rng.normal(size=dim), rng.uniform(0.5, 2.0, size=dim)
                w, b = rng.normal(size=(classes, dim)), rng.normal(size=classes)
                expected = reference(x, mean, scale, w, b)
                variants = ["scalar", "dispatch"] + (["avx2"] if LIB.hirumae_kernel_has_avx2() else [])
                for variant in variants:
                    got = native_kernel.predict_probs_native(LIB, x, mean, scale, w, b, variant)
                    self.assertEqual(got.shape, (n, classes))
                    if n:
                        np.testing.assert_allclose(got, expected, atol=1e-12, rtol=0)
                        np.testing.assert_allclose(got.sum(axis=1), 1.0, atol=1e-12)

    def test_trained_model_matches_numpy_path(self) -> None:
        model, _ = load_checkpoint(CHECKPOINT)
        x = np.random.default_rng(2).normal(size=(200, model.feature_dim)) * model.scale + model.mean
        np.testing.assert_allclose(model.predict_probs(x), model.predict_probs_numpy(x), atol=1e-12)

    def test_out_of_range_is_rejected(self) -> None:
        zero = ctypes.POINTER(ctypes.c_double)()
        self.assertEqual(LIB.hirumae_predict_probs(1, 300, 9, zero, zero, zero, zero, zero, zero), -1)
        self.assertEqual(LIB.hirumae_predict_probs(1, 8, 100, zero, zero, zero, zero, zero, zero), -1)

    def test_shape_mismatch_raises(self) -> None:
        with self.assertRaises(ValueError):
            native_kernel.predict_probs_native(LIB, np.zeros((1, 4)), np.zeros(4), np.ones(4), np.zeros((3, 5)), np.zeros(3))


if __name__ == "__main__":
    unittest.main()
