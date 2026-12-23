"""joint_experience.py の共有計画・重み計算・不正入力の拒否を検査する unittest（#238）。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

# tools/joint_experience を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "joint_experience"))

import joint_experience as je  # noqa: E402


# {
#   "責務": {"make_trajectory": "テスト用の軌跡を作る"},
#   "処理": ["step ごとに action と behavior_prob を入れた辞書を作る"],
#   "引数": {"traj_id": "軌跡 ID", "probs": "step ごとの収集時の行動確率の配列", "ret": "軌跡の結果値"},
#   "戻り値": {"trajectory": "id・steps・return を持つ辞書"},
#   "副作用": {}
# }
def make_trajectory(traj_id: str, probs: list[float], ret: float = 1.0) -> dict:
    steps = [{"action": f"m{i}", "behavior_prob": p} for i, p in enumerate(probs)]
    return {"id": traj_id, "steps": steps, "return": ret}


# {
#   "責務": {"SharedReuseTest": "学習者間で軌跡プールを共有する計画の性質を検査する"},
#   "処理": ["同じ seed なら同じ計画になる", "件数を全軌跡にすると全学習者が同じ軌跡を使う", "件数が軌跡数を超えると拒否する"],
#   "副作用": {}
# }
class SharedReuseTest(unittest.TestCase):

    def setUp(self) -> None:
        self.ids = ["g1", "g2", "g3", "g4"]
        self.learners = ["main", "exploiter-1", "specialist-1"]

    def test_same_seed_gives_same_plan(self) -> None:
        first = je.plan_shared_reuse(self.ids, self.learners, 2, "seed-a")
        second = je.plan_shared_reuse(self.ids, self.learners, 2, "seed-a")
        self.assertEqual(first, second)

    def test_full_pool_is_shared_by_every_learner(self) -> None:
        plan = je.plan_shared_reuse(self.ids, self.learners, len(self.ids), "seed-b")
        for name in self.learners:
            self.assertEqual(sorted(plan["learners"][name]), sorted(self.ids))
        for traj_id in self.ids:
            self.assertEqual(plan["usage"][traj_id], len(self.learners))

    def test_each_learner_draws_without_duplicates(self) -> None:
        plan = je.plan_shared_reuse(self.ids, self.learners, 3, "seed-c")
        for name in self.learners:
            picked = plan["learners"][name]
            self.assertEqual(len(picked), 3)
            self.assertEqual(len(set(picked)), 3)
        self.assertEqual(sum(plan["usage"].values()), 3 * len(self.learners))

    def test_per_learner_over_pool_is_rejected(self) -> None:
        with self.assertRaises(je.JointExperienceError):
            je.plan_shared_reuse(self.ids, self.learners, 5, "seed-d")

    def test_duplicate_learner_names_are_rejected(self) -> None:
        with self.assertRaises(je.JointExperienceError):
            je.plan_shared_reuse(self.ids, ["main", "main"], 1, "seed-e")


# {
#   "責務": {"WeightTest": "3方式の重みの式、頭打ち、下限、混合の比率を検査する"},
#   "処理": ["ratio が上限で頭打ちになるか見る", "探索拡張が下限を持つか見る", "hybrid が両者の混合になるか見る", "未知の方式と不正な確率を拒否する"],
#   "副作用": {}
# }
class WeightTest(unittest.TestCase):

    def test_conservative_clips_ratio_to_upper(self) -> None:
        self.assertAlmostEqual(je.method_weight("conservative", 0.9, 0.3), je.RATIO_CLIP_UPPER)
        self.assertAlmostEqual(je.method_weight("conservative", 0.1, 0.5), 0.2)
        self.assertAlmostEqual(je.method_weight("conservative", 0.0, 0.5), 0.0)

    def test_exploration_keeps_floor(self) -> None:
        self.assertAlmostEqual(je.method_weight("exploration_augmented", 0.0, 0.5), je.EXPLORATION_FLOOR)
        self.assertAlmostEqual(je.method_weight("exploration_augmented", 0.1, 0.5), 0.2)

    def test_hybrid_mixes_both(self) -> None:
        cons = je.method_weight("conservative", 0.0, 0.5)
        expl = je.method_weight("exploration_augmented", 0.0, 0.5)
        mixed = je.method_weight("hybrid", 0.0, 0.5)
        self.assertAlmostEqual(mixed, je.HYBRID_ALPHA * cons + (1 - je.HYBRID_ALPHA) * expl)
        self.assertGreaterEqual(mixed, cons)
        self.assertLessEqual(mixed, expl)

    def test_unknown_method_is_rejected(self) -> None:
        with self.assertRaises(je.JointExperienceError):
            je.method_weight("unknown", 0.5, 0.5)

    def test_behavior_prob_zero_is_rejected(self) -> None:
        with self.assertRaises(je.JointExperienceError):
            je.method_weight("conservative", 0.5, 0.0)

    def test_nan_and_bool_are_rejected(self) -> None:
        with self.assertRaises(je.JointExperienceError):
            je.importance_ratio(math.nan, 0.5)
        with self.assertRaises(je.JointExperienceError):
            je.importance_ratio(True, 0.5)

    def test_trajectory_weights_follow_steps(self) -> None:
        traj = make_trajectory("g1", [0.5, 0.25])
        weights = je.trajectory_weights(traj, [0.25, 0.5], "conservative")
        self.assertEqual(len(weights), 2)
        self.assertAlmostEqual(weights[0], 0.5)
        self.assertAlmostEqual(weights[1], 1.0)

    def test_trajectory_weights_reject_length_mismatch(self) -> None:
        traj = make_trajectory("g1", [0.5, 0.25])
        with self.assertRaises(je.JointExperienceError):
            je.trajectory_weights(traj, [0.5], "hybrid")


# {
#   "責務": {"TrajectoryCheckTest": "共通対局データの軌跡の検査と拒否を確認する"},
#   "処理": ["正しい軌跡を通す", "空・重複・steps 欠落・確率 0・return の NaN を拒否する"],
#   "副作用": {}
# }
class TrajectoryCheckTest(unittest.TestCase):

    def test_valid_trajectories_return_ids(self) -> None:
        trajs = [make_trajectory("a", [0.5]), make_trajectory("b", [1.0], ret=-1.0)]
        self.assertEqual(je.check_trajectories(trajs), ["a", "b"])

    def test_invalid_trajectories_are_rejected(self) -> None:
        bad_cases = [
            [],
            [make_trajectory("a", [0.5]), make_trajectory("a", [0.5])],
            [{"id": "a", "steps": [], "return": 0.0}],
            [make_trajectory("a", [0.0])],
            [make_trajectory("a", [0.5], ret=math.nan)],
        ]
        for case in bad_cases:
            with self.subTest(case=case):
                with self.assertRaises(je.JointExperienceError):
                    je.check_trajectories(case)


if __name__ == "__main__":
    unittest.main()
