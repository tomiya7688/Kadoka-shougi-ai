"""Teacher Gap 対策・信念 target・特権 ablation の検査（Issue #316）。"""

from __future__ import annotations

import unittest

import numpy as np

from support import FixedExpert  # noqa: E402
from privileged_distill.ablation import AblationCase, run_ablation  # noqa: E402
from privileged_distill.belief import belief_target, perfect_information_target  # noqa: E402
from privileged_distill.curriculum import assistant_mix, capacity_mask, irreducible_uncertainty, progressive_masks, temperature_schedule  # noqa: E402
from privileged_distill.teacher import RichTarget, TeacherCommittee  # noqa: E402


def _target(policy, value):
    p = np.asarray(policy, dtype=np.float64)
    return RichTarget(p, value, (0.5, 0.0, 0.5), p.max() - p, 1.0, 0.0, 0.0, int(np.argmax(p)), ("t",), 1.0)


class CurriculumTest(unittest.TestCase):
    # {
    #   "責務": {"test_irreducible_uncertainty_range": "予測可能な target は低く、ランダムな target は高く出ることを確かめる"},
    #   "処理": ["線形な関係の y と、x と無関係な y で比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_irreducible_uncertainty_range(self):
        rng = np.random.default_rng(0)
        x = rng.standard_normal((200, 3))
        y_linear = x @ np.array([0.5, -0.2, 0.1])
        y_noise = rng.standard_normal(200)
        self.assertLess(irreducible_uncertainty(x, y_linear), 0.01)
        self.assertGreater(irreducible_uncertainty(x, y_noise), 0.8)

    # {
    #   "責務": {"test_progressive_masks_grow": "段が進むほど残す行が増え、最後は全体になることを確かめる"},
    #   "処理": ["難易度から 3 段のマスクを作り、件数の単調増加を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_progressive_masks_grow(self):
        d = np.array([0.9, 0.1, 0.5, 0.3, 0.7, 0.2])
        masks = progressive_masks(d, 3)
        counts = [int(m.sum()) for m in masks]
        self.assertEqual(counts, sorted(counts))
        self.assertEqual(counts[-1], len(d))
        self.assertTrue(masks[0][np.argmin(d)])
        self.assertEqual(int(capacity_mask(d, 0.5).sum()), 4)

    # {
    #   "責務": {"test_schedule_and_mix": "温度の減衰と中間教師の混合の規則を確かめる"},
    #   "処理": ["段ごとに温度が下がること、混合が和 1 になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_schedule_and_mix(self):
        self.assertLess(temperature_schedule(1.0, 2, 0.5), temperature_schedule(1.0, 1, 0.5))
        mixed = assistant_mix(np.array([0.5, 0.5]), np.array([0.9, 0.1]), 0.25)
        self.assertAlmostEqual(float(mixed.sum()), 1.0)
        with self.assertRaises(ValueError):
            assistant_mix(np.array([1.0]), np.array([1.0]), 1.5)


class BeliefTest(unittest.TestCase):
    # {
    #   "責務": {"test_belief_uses_only_consistent_states": "公開観測と整合しない隠れ状態が結果に効かないことを確かめる"},
    #   "処理": ["整合しない状態に極端な教師出力を入れ、結果が変わらないことを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_belief_uses_only_consistent_states(self):
        def teacher(obs, hidden):
            return _target([0.7, 0.3] if hidden == 0 else [0.1, 0.9], 0.5 if hidden == 0 else -0.5)

        def likelihood(obs, hidden):
            return 0.0 if (obs == "A" and hidden == 2) else 1.0

        clean = belief_target("A", [0, 1, 2], teacher, likelihood)
        self.assertEqual(clean.consistent_count, 2)
        np.testing.assert_allclose(clean.soft_policy, [0.4, 0.6])
        self.assertAlmostEqual(clean.value, 0.0)
        with self.assertRaises(ValueError):
            belief_target("A", [2], teacher, likelihood)

    # {
    #   "責務": {"test_belief_differs_from_perfect_information": "真の隠れ状態だけの target と信念 target が区別されることを確かめる"},
    #   "処理": ["真の隠れ状態 0 で完全情報 target を作り、信念 target と比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_belief_differs_from_perfect_information(self):
        def teacher(obs, hidden):
            return _target([0.7, 0.3] if hidden == 0 else [0.1, 0.9], 0.0)

        perfect = perfect_information_target("A", 0, teacher)
        belief = belief_target("A", [0, 1], teacher, lambda o, h: 1.0)
        self.assertFalse(np.allclose(perfect["policy"], belief.soft_policy))
        self.assertGreater(belief.effective_sample_size, 1.0)


class AblationTest(unittest.TestCase):
    # {
    #   "責務": {"test_ablation_hides_hidden_info_when_disabled": "隠し情報を使わない条件では教師が隠し項目を見ないことを確かめる"},
    #   "処理": ["隠し項目を記録する専門家で、条件ごとに見えた鍵を比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_ablation_hides_hidden_info_when_disabled(self):
        seen = {}

        class Recorder(FixedExpert):
            def evaluate(self, state, budget):
                seen.setdefault(self.name, set()).update(state.keys())
                return super().evaluate(state, budget)

        experts = {"deep": Recorder("deep", [0.6, 0.4], 0.1, cost=2.0)}
        states = [{"board": 1, "hidden_hand": 2}]
        cases = [
            AblationCase("no_hidden", ("deep",), 10.0, use_hidden_info=False),
            AblationCase("with_hidden", ("deep",), 10.0, use_hidden_info=True),
        ]
        rows = run_ablation(cases, experts, states, ["hidden_hand"], lambda case, targets: float(len(targets)))
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[0].compute_units, 2.0)
        self.assertGreater(rows[0].strength_per_unit, 0.0)
        self.assertIn("board", seen["deep"])
        observed_keys = []

        class Keys(FixedExpert):
            def evaluate(self, state, budget):
                observed_keys.append(set(state))
                return super().evaluate(state, budget)

        run_ablation(cases[:1], {"deep": Keys("deep", [0.6, 0.4], 0.1, cost=1.0)}, states, ["hidden_hand"], lambda c, t: 0.0)
        self.assertEqual(observed_keys, [{"board"}])


if __name__ == "__main__":
    unittest.main()
