"""apprentice_guide.py の合法手による prior 変換を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/learning_core を package として import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import numpy as np  # noqa: E402

from learning_core import apprentice_guide  # noqa: E402


# {
#   "責務": {"ApprenticeGuideTest": "生徒の方策から合法手上の prior を作る処理と不正入力の拒否を検査する"},
#   "処理": ["各関数の正常系と不正入力の拒否を確認する"],
#   "補足": ["数値は許容誤差つきで比べる"]
# }
class ApprenticeGuideTest(unittest.TestCase):
    # {
    #   "責務": {"test_prior_keeps_only_legal_moves": "非合法手の確率が 0 になり、合法手の比率が保たれることを確認する"},
    #   "処理": ["4 手中 2 手が合法な方策を変換し、合計と比率を見る"],
    #   "副作用": {}
    # }
    def test_prior_keeps_only_legal_moves(self) -> None:
        prior = apprentice_guide.guided_search_prior([0.1, 0.3, 0.4, 0.2], [True, True, False, False])
        self.assertAlmostEqual(float(prior.sum()), 1.0)
        self.assertEqual(float(prior[2]), 0.0)
        self.assertEqual(float(prior[3]), 0.0)
        self.assertAlmostEqual(float(prior[1] / prior[0]), 3.0)

    # {
    #   "責務": {"test_prior_renormalizes_unnormalized_input": "合計が 1 でない方策も合法手の中で正規化されることを確認する"},
    #   "処理": ["合計 2 の方策を変換し、合計 1 と比率を見る"],
    #   "副作用": {}
    # }
    def test_prior_renormalizes_unnormalized_input(self) -> None:
        prior = apprentice_guide.guided_search_prior([1.0, 1.0, 0.0], [True, True, True])
        self.assertAlmostEqual(float(prior.sum()), 1.0)
        self.assertAlmostEqual(float(prior[0]), 0.5)

    # {
    #   "責務": {"test_prior_rejects_invalid_input": "次元不一致、負の値、合法手なし、合法手の確率 0 を拒否することを確認する"},
    #   "処理": ["不正な引数を 1 つずつ渡し、ValueError を確認する"],
    #   "副作用": {}
    # }
    def test_prior_rejects_invalid_input(self) -> None:
        with self.assertRaises(ValueError):
            apprentice_guide.guided_search_prior([], [])
        with self.assertRaises(ValueError):
            apprentice_guide.guided_search_prior([0.5, 0.5], [True])
        with self.assertRaises(ValueError):
            apprentice_guide.guided_search_prior([0.5, -0.5], [True, True])
        with self.assertRaises(ValueError):
            apprentice_guide.guided_search_prior([0.5, float("nan")], [True, True])
        with self.assertRaises(ValueError):
            apprentice_guide.guided_search_prior([0.5, 0.5], [False, False])
        with self.assertRaises(ValueError):
            apprentice_guide.guided_search_prior([0.5, 0.0], [False, True])

    # {
    #   "責務": {"test_mix_keeps_legal_only_and_sums_to_one": "一様分布との混合で合計 1 と非合法手 0 が保たれ、混合比どおりになることを確認する"},
    #   "処理": ["合法手 3 手の prior を epsilon 0.5 で混ぜ、各値と合計を見る"],
    #   "副作用": {}
    # }
    def test_mix_keeps_legal_only_and_sums_to_one(self) -> None:
        mixed = apprentice_guide.mix_prior_with_uniform([0.5, 0.5, 0.0, 0.0], [True, True, True, False], epsilon=0.5)
        self.assertAlmostEqual(float(mixed.sum()), 1.0)
        self.assertEqual(float(mixed[3]), 0.0)
        self.assertAlmostEqual(float(mixed[0]), 0.5 * 0.5 + 0.5 / 3.0)
        self.assertAlmostEqual(float(mixed[2]), 0.5 / 3.0)

    # {
    #   "責務": {"test_mix_with_zero_epsilon_returns_prior": "epsilon 0 では prior がそのまま返ることを確認する"},
    #   "処理": ["epsilon を 0 にして prior と同じ値になるかを見る"],
    #   "副作用": {}
    # }
    def test_mix_with_zero_epsilon_returns_prior(self) -> None:
        mixed = apprentice_guide.mix_prior_with_uniform([0.2, 0.8], [True, True], epsilon=0.0)
        self.assertAlmostEqual(float(mixed[0]), 0.2)
        self.assertAlmostEqual(float(mixed[1]), 0.8)

    # {
    #   "責務": {"test_mix_rejects_invalid_input": "次元不一致、合計 1 でない prior、非合法手の正の値、範囲外の epsilon を拒否することを確認する"},
    #   "処理": ["不正な引数を 1 つずつ渡し、ValueError を確認する"],
    #   "副作用": {}
    # }
    def test_mix_rejects_invalid_input(self) -> None:
        with self.assertRaises(ValueError):
            apprentice_guide.mix_prior_with_uniform([0.5, 0.5], [True])
        with self.assertRaises(ValueError):
            apprentice_guide.mix_prior_with_uniform([0.3, 0.3], [True, True])
        with self.assertRaises(ValueError):
            apprentice_guide.mix_prior_with_uniform([0.5, 0.5], [True, False])
        with self.assertRaises(ValueError):
            apprentice_guide.mix_prior_with_uniform([0.5, 0.5], [False, False])
        with self.assertRaises(ValueError):
            apprentice_guide.mix_prior_with_uniform([0.5, 0.5], [True, True], epsilon=1.5)
        with self.assertRaises(ValueError):
            apprentice_guide.mix_prior_with_uniform([0.5, 0.5], [True, True], epsilon=-0.1)


if __name__ == "__main__":
    unittest.main()
