"""policy_distill.py の soft target・教師の重み・不一致の記録・損失を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

import numpy as np

# tools/policy_distill を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "policy_distill"))

import policy_distill as pd  # noqa: E402


# {
#   "責務": {"teacher": "テスト用の TeacherPolicy を作る"},
#   "処理": ["TeacherPolicy を既定の引数で作る"],
#   "引数": {"teacher_id": "教師の識別子", "distribution": "着手から確率への辞書", "strength": "強さ", "confidence": "確信度"},
#   "戻り値": {"teacher": "TeacherPolicy"}
# }
def teacher(teacher_id: str, distribution: dict, strength: float = 1.0, confidence: float = 1.0):
    return pd.TeacherPolicy(
        teacher_id=teacher_id,
        kind="full",
        distribution=distribution,
        strength=strength,
        confidence=confidence,
    )


class TeacherWeightTest(unittest.TestCase):
    # {"責務": {"test_weights_follow_strength_times_confidence": "重みが強さ×確信度の比で、和が 1 になることを検査する"}}
    def test_weights_follow_strength_times_confidence(self):
        teachers = [
            teacher("a", {"7g7f": 1.0}, strength=2.0, confidence=0.5),
            teacher("b", {"2g2f": 1.0}, strength=1.0, confidence=1.0),
        ]
        weights = pd.teacher_weights(teachers)
        self.assertAlmostEqual(float(weights.sum()), 1.0)
        self.assertAlmostEqual(float(weights[0]), 0.5)
        self.assertAlmostEqual(float(weights[1]), 0.5)

    # {"責務": {"test_zero_total_strength_is_error": "強さ×確信度の合計が 0 のとき均等な重みへ逃げず失敗することを検査する"}}
    def test_zero_total_strength_is_error(self):
        teachers = [teacher("a", {"7g7f": 1.0}, strength=0.0), teacher("b", {"2g2f": 1.0}, strength=0.0)]
        with self.assertRaises(ValueError):
            pd.teacher_weights(teachers)


class SoftTargetTest(unittest.TestCase):
    # {"責務": {"test_disagreeing_teachers_give_soft_target": "意見が割れた教師の混合が one-hot にならず、重みの加重平均になることを検査する"}}
    def test_disagreeing_teachers_give_soft_target(self):
        teachers = [
            teacher("a", {"7g7f": 1.0}, strength=3.0),
            teacher("b", {"2g2f": 1.0}, strength=1.0),
        ]
        actions, target, _ = pd.soft_target(teachers)
        self.assertEqual(actions, ["2g2f", "7g7f"])
        np.testing.assert_allclose(target, [0.25, 0.75])
        self.assertAlmostEqual(float(target.sum()), 1.0)

    # {"責務": {"test_missing_move_counts_as_zero": "教師の分布に無い着手は 0 として混ぜることを検査する"}}
    def test_missing_move_counts_as_zero(self):
        teachers = [teacher("a", {"7g7f": 0.6, "2g2f": 0.4}), teacher("b", {"7g7f": 1.0})]
        actions, target, _ = pd.soft_target(teachers)
        self.assertEqual(actions, ["2g2f", "7g7f"])
        np.testing.assert_allclose(target, [0.2, 0.8])

    # {"責務": {"test_temperature_flattens_target": "温度を上げると target が平らになり、温度 0 は不正として失敗することを検査する"}}
    def test_temperature_flattens_target(self):
        teachers = [teacher("a", {"7g7f": 0.9, "2g2f": 0.1})]
        _, sharp, _ = pd.soft_target(teachers, temperature=1.0)
        _, flat, _ = pd.soft_target(teachers, temperature=4.0)
        self.assertGreater(pd._entropy(flat), pd._entropy(sharp))
        self.assertAlmostEqual(float(flat.sum()), 1.0)
        with self.assertRaises(ValueError):
            pd.soft_target(teachers, temperature=0.0)


class DisagreementRecordTest(unittest.TestCase):
    # {"責務": {"test_record_keeps_each_teacher_distribution": "記録に各教師の元の分布と重みが残り、不一致の数値が出ることを検査する"}}
    def test_record_keeps_each_teacher_distribution(self):
        teachers = [
            teacher("full", {"7g7f": 1.0}, strength=2.0),
            teacher("ext", {"2g2f": 1.0}, strength=1.0),
        ]
        record = pd.build_distill_record(teachers)
        self.assertEqual([t["teacher_id"] for t in record["teachers"]], ["full", "ext"])
        self.assertEqual(record["teachers"][0]["distribution"], {"7g7f": 1.0})
        self.assertAlmostEqual(record["teachers"][0]["weight"], 2.0 / 3.0)
        self.assertEqual(record["disagreement"]["distinct_top_moves"], 2)
        self.assertAlmostEqual(record["disagreement"]["max_js"], float(np.log(2.0)))
        self.assertEqual(record["disagreement"]["pair_count"], 1)

    # {"責務": {"test_identical_teachers_have_no_disagreement": "同じ分布の教師どうしは不一致 0 になることを検査する"}}
    def test_identical_teachers_have_no_disagreement(self):
        teachers = [teacher("a", {"7g7f": 0.7, "2g2f": 0.3}), teacher("b", {"7g7f": 0.7, "2g2f": 0.3})]
        summary = pd.build_distill_record(teachers)["disagreement"]
        self.assertAlmostEqual(summary["mean_js"], 0.0, places=12)
        self.assertEqual(summary["distinct_top_moves"], 1)

    # {"責務": {"test_single_teacher_has_no_pairs": "教師が1人のとき不一致の組が無いことを検査する"}}
    def test_single_teacher_has_no_pairs(self):
        summary = pd.build_distill_record([teacher("only", {"7g7f": 1.0})])["disagreement"]
        self.assertEqual(summary["pair_count"], 0)
        self.assertEqual(summary["mean_js"], 0.0)


class TeacherInputTest(unittest.TestCase):
    # {"責務": {"test_invalid_teacher_inputs_are_rejected": "種類・確率の和・確信度・識別子の重複など不正な入力を拒否することを検査する"}}
    def test_invalid_teacher_inputs_are_rejected(self):
        with self.assertRaises(ValueError):
            pd.TeacherPolicy("x", "unknown", {"7g7f": 1.0}, 1.0, 1.0)
        with self.assertRaises(ValueError):
            teacher("x", {"7g7f": 0.5})
        with self.assertRaises(ValueError):
            teacher("x", {"7g7f": -0.5, "2g2f": 1.5})
        with self.assertRaises(ValueError):
            teacher("x", {"7g7f": 1.0}, confidence=1.5)
        with self.assertRaises(ValueError):
            pd.soft_target([teacher("same", {"7g7f": 1.0}), teacher("same", {"2g2f": 1.0})])
        with self.assertRaises(ValueError):
            pd.soft_target([])


class SoftLossTest(unittest.TestCase):
    # {"責務": {"test_gradient_matches_numerical_gradient": "損失の勾配が数値微分と一致することを検査する"}}
    def test_gradient_matches_numerical_gradient(self):
        rng = np.random.default_rng(0)
        logits = rng.normal(size=5)
        target = np.array([0.1, 0.2, 0.0, 0.5, 0.2])
        analytic = pd.soft_cross_entropy_grad(logits, target)
        eps = 1e-6
        numeric = np.zeros_like(logits)
        for i in range(len(logits)):
            up, down = logits.copy(), logits.copy()
            up[i] += eps
            down[i] -= eps
            numeric[i] = (pd.soft_cross_entropy(up, target) - pd.soft_cross_entropy(down, target)) / (2 * eps)
        np.testing.assert_allclose(analytic, numeric, atol=1e-6)

    # {"責務": {"test_loss_minimum_is_target_entropy": "生徒が target と同じ分布のとき損失が target のエントロピーになることを検査する"}}
    def test_loss_minimum_is_target_entropy(self):
        target = np.array([0.25, 0.75])
        logits = np.log(target)
        self.assertAlmostEqual(pd.soft_cross_entropy(logits, target), pd._entropy(target), places=10)
        np.testing.assert_allclose(pd.soft_cross_entropy_grad(logits, target), [0.0, 0.0], atol=1e-12)

    # {"責務": {"test_target_sum_must_be_one": "target の和が 1 でないとき損失の計算を拒否することを検査する"}}
    def test_target_sum_must_be_one(self):
        with self.assertRaises(ValueError):
            pd.soft_cross_entropy(np.zeros(2), np.array([0.2, 0.2]))


if __name__ == "__main__":
    unittest.main()
