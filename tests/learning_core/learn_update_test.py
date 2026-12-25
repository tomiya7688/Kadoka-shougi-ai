"""learn_update.py の更新式・学習率の推定・許容量の推定を検査する unittest（Issue #428）。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

# tools/learning_core を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "learning_core"))

import learn_cycle  # noqa: E402
import learn_update  # noqa: E402


# 損失 L(θ) = Σ a_i θ_i² / 2（曲率 a_i）。勾配は a_i θ_i。
def _quad(curv):
    def loss(theta):
        return sum(a * t * t for a, t in zip(curv, theta)) / 2.0

    def grad(theta):
        return [a * t for a, t in zip(curv, theta)]

    return loss, grad


# {
#   "責務": {"UpdateParametersTest": "勾配法の1ステップの式と入力検査を検査する"},
#   "処理": ["θ − lr × 勾配 の値を確かめる", "不正な学習率と長さの違いを拒否することを確かめる"],
#   "副作用": {"なし": "純粋な関数のみ"}
# }
class UpdateParametersTest(unittest.TestCase):
    # {
    #   "責務": {"test_step_matches_formula": "更新後の値が θ − lr × 勾配 に一致することを確かめる"},
    #   "処理": ["θ=[1, 2]、勾配=[0.5, −1]、lr=0.1 で更新する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_step_matches_formula(self) -> None:
        theta = [1.0, 2.0]
        out = learn_update.update_parameters(theta, [0.5, -1.0], 0.1)
        self.assertAlmostEqual(out[0], 0.95)
        self.assertAlmostEqual(out[1], 2.1)
        self.assertEqual(theta, [1.0, 2.0])

    # {
    #   "責務": {"test_rejects_bad_input": "学習率が正でない、長さが違う場合に ValueError になることを確かめる"},
    #   "処理": ["lr=0、lr=nan、長さ違いを渡す"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            learn_update.update_parameters([1.0], [1.0], 0.0)
        with self.assertRaises(ValueError):
            learn_update.update_parameters([1.0], [1.0], float("nan"))
        with self.assertRaises(ValueError):
            learn_update.update_parameters([1.0, 2.0], [1.0], 0.1)


# {
#   "責務": {"StepSizeTest": "学習率の推定（初期式・BB 式・後退探索）を検査する"},
#   "処理": ["BB 式が曲率の逆数に一致することを確かめる", "後退探索で損失が減ることを確かめる", "推定できない入力を拒否することを確かめる"],
#   "副作用": {"なし": "純粋な関数のみ"}
# }
class StepSizeTest(unittest.TestCase):
    # {
    #   "責務": {"test_initial_step_is_unit_length": "初期の学習率で移動量が長さ 1 になることを確かめる"},
    #   "処理": ["勾配 [3, 4] の初期学習率は 1/5 になる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_initial_step_is_unit_length(self) -> None:
        self.assertAlmostEqual(learn_update.initial_step([3.0, 4.0]), 0.2)
        with self.assertRaises(ValueError):
            learn_update.initial_step([0.0, 0.0])

    # {
    #   "責務": {"test_bb_step_recovers_inverse_curvature": "二次関数で BB 式が 1/曲率 に一致することを確かめる"},
    #   "処理": ["曲率 [4, 4] の二次関数で、2 点の差から学習率を求める"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_bb_step_recovers_inverse_curvature(self) -> None:
        _, grad = _quad([4.0, 4.0])
        prev, cur = [1.0, -2.0], [0.5, 0.25]
        s = [c - p for c, p in zip(cur, prev)]
        y = [a - b for a, b in zip(grad(cur), grad(prev))]
        self.assertAlmostEqual(learn_update.bb_step(s, y), 0.25)

    # {
    #   "責務": {"test_bb_step_rejects_non_positive_curvature": "s·y が正でないと拒否することを確かめる"},
    #   "処理": ["s·y が負になる組を渡す"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_bb_step_rejects_non_positive_curvature(self) -> None:
        with self.assertRaises(ValueError):
            learn_update.bb_step([1.0], [-1.0])

    # {
    #   "責務": {"test_choose_step_decreases_loss": "choose_step の更新で損失が減り、学習率が推定されることを確かめる"},
    #   "処理": ["曲率の異なる二次関数で、初回と2回目の更新を行い損失の減少を調べる", "2回目が BB 式で推定されることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_choose_step_decreases_loss(self) -> None:
        loss, grad = _quad([1.0, 10.0])
        theta = [3.0, 2.0]
        first = learn_update.choose_step(theta, grad(theta), loss)
        self.assertTrue(first["accepted"])
        self.assertEqual(first["method"], "initial")
        self.assertLess(loss(first["theta"]), loss(theta))

        second = learn_update.choose_step(
            first["theta"], grad(first["theta"]), loss, prev=(theta, grad(theta))
        )
        self.assertTrue(second["accepted"])
        self.assertEqual(second["method"], "bb")
        self.assertLess(loss(second["theta"]), loss(first["theta"]))

    # {
    #   "責務": {"test_armijo_rejects_when_no_decrease_possible": "損失が減らせない時は更新せず不採用にすることを確かめる"},
    #   "処理": ["損失が常に増える関数で後退探索を行い、θ が変わらないことを調べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_armijo_rejects_when_no_decrease_possible(self) -> None:
        # 損失 −θ は、どの学習率でも θ − lr × 1 で増えるため、減る更新は存在しない。
        theta = [1.0]
        result = learn_update.armijo_step(theta, [1.0], lambda t: -t[0], 1.0)
        self.assertFalse(result["accepted"])
        self.assertEqual(result["theta"], [1.0])
        self.assertEqual(result["halvings"], learn_update.MAX_HALVINGS)


# {
#   "責務": {"NoiseToleranceTest": "雑音からの許容量の推定を検査する"},
#   "処理": ["同じ値の繰り返しは許容量 0 になることを確かめる", "標準偏差と係数の掛け算を確かめる", "測定が足りない時を拒否することを確かめる"],
#   "副作用": {"なし": "純粋な関数のみ"}
# }
class NoiseToleranceTest(unittest.TestCase):
    # {
    #   "責務": {"test_constant_samples_give_zero": "同じ値の繰り返しで許容量が 0 になることを確かめる"},
    #   "処理": ["[0.5, 0.5, 0.5] の許容量を求める"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_constant_samples_give_zero(self) -> None:
        self.assertEqual(learn_update.estimate_tolerance([0.5, 0.5, 0.5]), 0.0)

    # {
    #   "責務": {"test_tolerance_is_k_times_sample_stdev": "許容量が k × 標本標準偏差に一致することを確かめる"},
    #   "処理": ["[0, 2] の標本標準偏差は √2 で、k=2 なら 2√2"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_tolerance_is_k_times_sample_stdev(self) -> None:
        self.assertAlmostEqual(learn_update.estimate_tolerance([0.0, 2.0]), 2.0 * math.sqrt(2.0))

    # {
    #   "責務": {"test_rejects_too_few_samples": "測定が2件未満の時に ValueError になることを確かめる"},
    #   "処理": ["1 件だけ渡す"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_rejects_too_few_samples(self) -> None:
        with self.assertRaises(ValueError):
            learn_update.estimate_tolerance([0.1])

    # {
    #   "責務": {"test_guards_feed_decide_adoption": "推定した許容量が learn_cycle.decide_adoption に渡せることを確かめる"},
    #   "処理": ["雑音から guards を作り、安全指標が許容内の更新を採用、超える更新を差し戻すことを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_guards_feed_decide_adoption(self) -> None:
        guards = learn_update.guards_from_noise({"safety": [0.0, 0.2]})
        before = {"win": 0.5, "safety": 0.8}
        ok = learn_cycle.decide_adoption(before, {"win": 0.6, "safety": 0.75}, "win", guards)
        self.assertEqual(ok["decision"], "adopt")
        ng = learn_cycle.decide_adoption(before, {"win": 0.6, "safety": 0.3}, "win", guards)
        self.assertEqual(ng["decision"], "revert")


if __name__ == "__main__":
    unittest.main()
