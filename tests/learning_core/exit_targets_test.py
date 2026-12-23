"""exit_targets.py の soft target 作成と信頼度による混合を検査する unittest。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

# tools/learning_core を package として import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import numpy as np  # noqa: E402

from learning_core import exit_targets  # noqa: E402


# {
#   "責務": {"ExitTargetTest": "soft target の分布条件、価値換算、信頼度による Full 手の重みを検査する"},
#   "処理": ["各関数の正常系と不正入力の拒否を確認する"],
#   "補足": ["数値は許容誤差つきで比べる"]
# }
class ExitTargetTest(unittest.TestCase):
    # {
    #   "責務": {"test_search_policy_is_distribution_and_ordered": "評価値が高い手ほど確率が高く、合計が 1 になることを確認する"},
    #   "処理": ["評価値 3 手を softmax し、合計と順序を見る"],
    #   "副作用": {}
    # }
    def test_search_policy_is_distribution_and_ordered(self) -> None:
        pi = exit_targets.search_policy_target([10.0, 50.0, -20.0], temperature_cp=100.0)
        self.assertAlmostEqual(float(pi.sum()), 1.0)
        self.assertGreater(pi[1], pi[0])
        self.assertGreater(pi[0], pi[2])

    # {
    #   "責務": {"test_search_policy_temperature_flattens": "温度を大きくすると分布が一様に近づくことを確認する"},
    #   "処理": ["同じ評価値を温度 100 と 100000 で比べる"],
    #   "副作用": {}
    # }
    def test_search_policy_temperature_flattens(self) -> None:
        sharp = exit_targets.search_policy_target([0.0, 100.0], temperature_cp=100.0)
        flat = exit_targets.search_policy_target([0.0, 100.0], temperature_cp=100000.0)
        self.assertAlmostEqual(float(sharp[1] / sharp[0]), math.e, places=6)
        self.assertAlmostEqual(float(flat[0]), 0.5, places=2)

    # {
    #   "責務": {"test_visit_policy_temperature": "訪問回数の比率と、温度 1 の既定値を確認する"},
    #   "処理": ["訪問回数 1:3 を温度 1 で正規化し、ゼロ回数の手が 0 になることも見る"],
    #   "副作用": {}
    # }
    def test_visit_policy_temperature(self) -> None:
        pi = exit_targets.visit_policy_target([1.0, 3.0, 0.0])
        np.testing.assert_allclose(pi, [0.25, 0.75, 0.0])

    # {
    #   "責務": {"test_value_target_range_and_sign": "価値換算が -1 から 1 の範囲で符号を保つことを確認する"},
    #   "処理": ["0、正、負、大きい値を換算する"],
    #   "副作用": {}
    # }
    def test_value_target_range_and_sign(self) -> None:
        self.assertEqual(exit_targets.value_target_from_cp(0.0), 0.0)
        self.assertGreater(exit_targets.value_target_from_cp(300.0), 0.0)
        self.assertLess(exit_targets.value_target_from_cp(-300.0), 0.0)
        self.assertLessEqual(abs(exit_targets.value_target_from_cp(1e7)), 1.0)

    # {
    #   "責務": {"test_full_move_is_capped": "信頼度が高くても Full 手の重みが上限を超えないことを確認する"},
    #   "処理": ["信頼度 0.9、上限 0.3 で混ぜ、Full 手の確率が 0.3 以下、合計 1 になることを見る"],
    #   "副作用": {}
    # }
    def test_full_move_is_capped(self) -> None:
        search_pi = np.array([0.6, 0.4])
        target = exit_targets.build_exit_target(
            search_pi, 0.2, observed_index=1, observed_v=-0.5, confidence=0.9, max_observed_weight=0.3
        )
        self.assertAlmostEqual(target.observed_weight, 0.3)
        self.assertAlmostEqual(float(target.pi.sum()), 1.0)
        np.testing.assert_allclose(target.pi, [0.7 * 0.6, 0.7 * 0.4 + 0.3])
        self.assertAlmostEqual(target.v, 0.7 * 0.2 + 0.3 * -0.5)

    # {
    #   "責務": {"test_low_confidence_ignores_full_move": "信頼度が下限未満なら Full 手を使わず、探索の分布だけにすることを確認する"},
    #   "処理": ["信頼度 0.2、下限 0.5 で作り、探索の分布と価値がそのまま残ることを見る"],
    #   "副作用": {}
    # }
    def test_low_confidence_ignores_full_move(self) -> None:
        search_pi = np.array([0.6, 0.4])
        target = exit_targets.build_exit_target(
            search_pi, 0.2, observed_index=1, observed_v=-0.9, confidence=0.2, min_confidence=0.5
        )
        self.assertEqual(target.observed_weight, 0.0)
        np.testing.assert_allclose(target.pi, search_pi)
        self.assertEqual(target.v, 0.2)

    # {
    #   "責務": {"test_no_observed_move_keeps_search": "Full 手がない局面は探索の分布と価値をそのまま使うことを確認する"},
    #   "処理": ["observed_index を None にして作る"],
    #   "副作用": {}
    # }
    def test_no_observed_move_keeps_search(self) -> None:
        target = exit_targets.build_exit_target([0.5, 0.5], -0.1, None, None, confidence=1.0)
        np.testing.assert_allclose(target.pi, [0.5, 0.5])
        self.assertEqual(target.v, -0.1)
        self.assertEqual(target.observed_weight, 0.0)

    # {
    #   "責務": {"test_invalid_inputs_are_rejected": "範囲外や空の入力を ValueError で拒否することを確認する"},
    #   "処理": ["代表的な不正入力を順に与え、例外を見る"],
    #   "副作用": {}
    # }
    def test_invalid_inputs_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            exit_targets.search_policy_target([])
        with self.assertRaises(ValueError):
            exit_targets.search_policy_target([1.0, float("nan")])
        with self.assertRaises(ValueError):
            exit_targets.search_policy_target([1.0], temperature_cp=0.0)
        with self.assertRaises(ValueError):
            exit_targets.visit_policy_target([0.0, 0.0])
        with self.assertRaises(ValueError):
            exit_targets.value_target_from_cp(float("inf"))
        with self.assertRaises(ValueError):
            exit_targets.build_exit_target([0.7, 0.2], 0.0, None, None, confidence=1.0)
        with self.assertRaises(ValueError):
            exit_targets.build_exit_target([0.5, 0.5], 0.0, 2, None, confidence=1.0)
        with self.assertRaises(ValueError):
            exit_targets.build_exit_target([0.5, 0.5], 0.0, 0, None, confidence=1.5)


if __name__ == "__main__":
    unittest.main()
