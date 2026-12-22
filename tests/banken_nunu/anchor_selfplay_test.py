"""番犬ヌーヌーの anchor-start 生成計画（分割 3）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import anchor_selfplay as asp  # noqa: E402


class SplitCountsTest(unittest.TestCase):
    def test_split_sums_to_total_and_rounds_half_up(self) -> None:
        self.assertEqual(asp.split_generation_counts(10, 0.7), (7, 3))
        self.assertEqual(asp.split_generation_counts(10, 0.0), (0, 10))
        self.assertEqual(asp.split_generation_counts(10, 1.0), (10, 0))
        self.assertEqual(asp.split_generation_counts(5, 0.5), (3, 2))  # 2.5 は切り上げ
        for total in range(0, 40):
            for ratio in (0.0, 0.1, 0.33, 0.7, 0.9, 1.0):
                anchor, full = asp.split_generation_counts(total, ratio)
                self.assertEqual(anchor + full, total)

    def test_invalid_inputs_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            asp.split_generation_counts(-1, 0.5)
        with self.assertRaises(ValueError):
            asp.split_generation_counts(10, 1.5)
        with self.assertRaises(ValueError):
            asp.split_generation_counts(10, float("nan"))


class BranchSeedTest(unittest.TestCase):
    def test_seed_is_deterministic_and_depends_on_every_input(self) -> None:
        base = asp.derive_branch_seed(1, "t", "a", 0)
        self.assertEqual(base, asp.derive_branch_seed(1, "t", "a", 0))
        self.assertNotEqual(base, asp.derive_branch_seed(2, "t", "a", 0))
        self.assertNotEqual(base, asp.derive_branch_seed(1, "u", "a", 0))
        self.assertNotEqual(base, asp.derive_branch_seed(1, "t", "b", 0))
        self.assertNotEqual(base, asp.derive_branch_seed(1, "t", "a", 1))
        self.assertTrue(0 <= base <= (1 << 63) - 1)

    def test_seed_rejects_invalid_values(self) -> None:
        with self.assertRaises(ValueError):
            asp.derive_branch_seed(-1, "t", "a", 0)
        with self.assertRaises(ValueError):
            asp.derive_branch_seed(1, "t", "a", -1)


class ProfileTest(unittest.TestCase):
    def test_profile_range_is_checked(self) -> None:
        with self.assertRaises(ValueError):
            asp.BranchProfile(1.5, 1, 1, 0.0, 0)
        with self.assertRaises(ValueError):
            asp.BranchProfile(0.0, 0, 1, 0.0, 0)
        with self.assertRaises(ValueError):
            asp.BranchProfile(0.0, 1, 0, 0.0, 0)
        with self.assertRaises(ValueError):
            asp.BranchProfile(0.0, 1, 1, 0.0, 1 << 63)

    def test_evaluation_profile_is_deterministic(self) -> None:
        profile = asp.evaluation_profile(7)
        self.assertEqual(profile.root_randomization, 0.0)
        self.assertEqual(profile.top_k, 1)
        self.assertEqual(profile.opponent_diversity, 0.0)
        self.assertEqual(profile.seed, 7)


class GenerationPlanTest(unittest.TestCase):
    def test_plan_matches_split_and_assigns_anchors_round_robin(self) -> None:
        config = asp.AnchorSelfplayConfig(
            territory_id="territory-a",
            anchor_ids=("anchor-1", "anchor-2"),
            total_games=10,
            anchor_ratio=0.7,
            base_seed=5,
        )
        jobs = asp.build_generation_plan(config)
        self.assertEqual(asp.count_kinds(jobs), {"anchor": 7, "full": 3})
        anchor_jobs = [job for job in jobs if job.kind == "anchor"]
        self.assertEqual([job.anchor_id for job in anchor_jobs[:4]], ["anchor-1", "anchor-2", "anchor-1", "anchor-2"])
        self.assertTrue(all(job.anchor_id is None for job in jobs if job.kind == "full"))
        seeds = [job.profile.seed for job in jobs]
        self.assertEqual(len(set(seeds)), len(seeds))

    def test_plan_is_reproducible(self) -> None:
        config = asp.AnchorSelfplayConfig(territory_id="t", anchor_ids=("a",), total_games=6, base_seed=9)
        self.assertEqual(asp.build_generation_plan(config), asp.build_generation_plan(config))

    def test_anchor_jobs_need_an_anchor(self) -> None:
        config = asp.AnchorSelfplayConfig(territory_id="t", anchor_ids=(), total_games=4, anchor_ratio=0.5)
        with self.assertRaises(ValueError):
            asp.build_generation_plan(config)
        full_only = asp.AnchorSelfplayConfig(territory_id="t", anchor_ids=(), total_games=4, anchor_ratio=0.0)
        self.assertEqual(asp.count_kinds(asp.build_generation_plan(full_only)), {"full": 4})

    def test_config_rejects_bad_identifiers(self) -> None:
        with self.assertRaises(ValueError):
            asp.AnchorSelfplayConfig(territory_id="", anchor_ids=("a",), total_games=1)
        with self.assertRaises(ValueError):
            asp.AnchorSelfplayConfig(territory_id="t", anchor_ids=("a", "a"), total_games=1)
        with self.assertRaises(ValueError):
            asp.AnchorSelfplayConfig(territory_id="t", anchor_ids=("",), total_games=1)


class TuneAnchorRatioTest(unittest.TestCase):
    def test_ratio_moves_toward_the_better_arm_within_bounds(self) -> None:
        # anchor 起点の勝率が高い → 割合を増やす
        self.assertAlmostEqual(asp.tune_anchor_ratio(0.5, 6, 10, 4, 10), 0.55)
        # anchor 起点の勝率が低い → 割合を減らす
        self.assertAlmostEqual(asp.tune_anchor_ratio(0.5, 4, 10, 6, 10), 0.45)
        # 同じ勝率なら変えない
        self.assertAlmostEqual(asp.tune_anchor_ratio(0.5, 5, 10, 5, 10), 0.5)
        # 上限・下限で止まる
        self.assertAlmostEqual(asp.tune_anchor_ratio(0.9, 9, 10, 1, 10), 0.9)
        self.assertAlmostEqual(asp.tune_anchor_ratio(0.3, 1, 10, 9, 10), 0.3)

    def test_ratio_is_kept_when_one_arm_has_no_games(self) -> None:
        self.assertAlmostEqual(asp.tune_anchor_ratio(0.6, 0, 0, 3, 10), 0.6)

    def test_invalid_results_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            asp.tune_anchor_ratio(0.5, 11, 10, 0, 1)
        with self.assertRaises(ValueError):
            asp.tune_anchor_ratio(0.5, 0, 1, 0, 1, step=0.0)
        with self.assertRaises(ValueError):
            asp.tune_anchor_ratio(0.5, 0, 1, 0, 1, bounds=(0.9, 0.3))


if __name__ == "__main__":
    unittest.main()
