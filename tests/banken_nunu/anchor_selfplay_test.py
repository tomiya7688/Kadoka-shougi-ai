"""番犬ヌーヌーの anchor-start 生成計画（分割 3）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))
sys.path.insert(0, str(REPO / "tools" / "usi_match"))

import anchor_selfplay as asp  # noqa: E402
from branch_fluctuation import FluctuationProfile  # noqa: E402

# 検査用の揺らぎ（値は検査用の固定値。既定値として使わない）
FLUCT = FluctuationProfile(root_randomization=0.5, top_k=2, branch_depth=3)


def make_config(**over) -> asp.AnchorSelfplayConfig:
    base = dict(
        territory_id="t",
        anchor_ids=("a",),
        total_games=4,
        anchor_ratio=0.5,
        base_seed=0,
        fluctuation=FLUCT,
    )
    base.update(over)
    return asp.AnchorSelfplayConfig(**base)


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


class EvaluationProfileTest(unittest.TestCase):
    def test_evaluation_profile_is_deterministic(self) -> None:
        profile = asp.evaluation_profile()
        self.assertEqual(profile.root_randomization, 0.0)
        self.assertEqual(profile.top_k, 1)
        self.assertEqual(profile.branch_depth, 0)


class GenerationPlanTest(unittest.TestCase):
    def test_plan_matches_split_and_assigns_anchors_round_robin(self) -> None:
        config = make_config(anchor_ids=("anchor-1", "anchor-2"), total_games=10, anchor_ratio=0.7, base_seed=5)
        jobs = asp.build_generation_plan(config)
        self.assertEqual(asp.count_kinds(jobs), {"anchor": 7, "full": 3})
        anchor_jobs = [job for job in jobs if job.kind == "anchor"]
        self.assertEqual([job.anchor_id for job in anchor_jobs[:4]], ["anchor-1", "anchor-2", "anchor-1", "anchor-2"])
        self.assertTrue(all(job.anchor_id is None for job in jobs if job.kind == "full"))
        seeds = [job.seed for job in jobs]
        self.assertEqual(len(set(seeds)), len(seeds))
        self.assertTrue(all(job.fluctuation == FLUCT for job in jobs))

    def test_plan_is_reproducible(self) -> None:
        config = make_config(anchor_ids=("a",), total_games=6, base_seed=9)
        self.assertEqual(asp.build_generation_plan(config), asp.build_generation_plan(config))

    def test_anchor_jobs_need_an_anchor(self) -> None:
        config = make_config(anchor_ids=(), total_games=4, anchor_ratio=0.5)
        with self.assertRaises(ValueError):
            asp.build_generation_plan(config)
        full_only = make_config(anchor_ids=(), total_games=4, anchor_ratio=0.0)
        self.assertEqual(asp.count_kinds(asp.build_generation_plan(full_only)), {"full": 4})

    def test_config_rejects_bad_identifiers_and_values(self) -> None:
        with self.assertRaises(ValueError):
            make_config(territory_id="")
        with self.assertRaises(ValueError):
            make_config(anchor_ids=("a", "a"))
        with self.assertRaises(ValueError):
            make_config(anchor_ids=("",))
        with self.assertRaises(ValueError):
            make_config(total_games=-1)
        with self.assertRaises(ValueError):
            make_config(fluctuation={"top_k": 2})


class OpeningsForRunnerTest(unittest.TestCase):
    def test_openings_follow_job_order(self) -> None:
        config = make_config(anchor_ids=("a1", "a2"), total_games=4, anchor_ratio=0.5)
        jobs = asp.build_generation_plan(config)
        routes = {"a1": ["7g7f", "3c3d"], "a2": ["2g2f"]}
        openings = asp.openings_for_runner(jobs, routes)
        self.assertEqual(openings, [["7g7f", "3c3d"], ["2g2f"], [], []])
        self.assertEqual(len(openings), len(jobs))

    def test_missing_route_and_bad_moves_are_rejected(self) -> None:
        jobs = asp.build_generation_plan(make_config(anchor_ids=("a1",), total_games=2, anchor_ratio=1.0))
        with self.assertRaises(ValueError):
            asp.openings_for_runner(jobs, {})
        with self.assertRaises(ValueError):
            asp.openings_for_runner(jobs, {"a1": ["7g7f", ""]})
        with self.assertRaises(ValueError):
            asp.openings_for_runner(jobs, {"a1": [7]})


class PlanCliTest(unittest.TestCase):
    def test_cli_writes_openings_and_rejects_unknown_keys(self) -> None:
        plan = {
            "territory_id": "t",
            "anchor_ids": ["a1"],
            "total_games": 2,
            "anchor_ratio": 0.5,
            "base_seed": 3,
            "fluctuation": {"root_randomization": 0.5, "top_k": 2, "branch_depth": 3},
            "anchor_routes": {"a1": ["7g7f"]},
        }
        with tempfile.TemporaryDirectory() as tmp:
            plan_path = os.path.join(tmp, "plan.json")
            out_path = os.path.join(tmp, "openings.json")
            with open(plan_path, "w", encoding="utf-8") as fp:
                json.dump(plan, fp)
            self.assertEqual(asp.main(["--plan", plan_path, "--out", out_path]), 0)
            with open(out_path, encoding="utf-8") as fp:
                self.assertEqual(json.load(fp), [["7g7f"], []])
            bad = dict(plan, extra=1)
            with open(plan_path, "w", encoding="utf-8") as fp:
                json.dump(bad, fp)
            self.assertEqual(asp.main(["--plan", plan_path, "--out", out_path]), 1)

    def test_cli_output_is_accepted_by_runner_openings_loader(self) -> None:
        # 生成計画の CLI の出力は、対局 runner の --openings の読み込みと件数の検査を通る（件数はペア数 = match.games / 2）
        import usi_match

        plan = {
            "territory_id": "t",
            "anchor_ids": ["a1", "a2"],
            "total_games": 4,
            "anchor_ratio": 0.5,
            "base_seed": 3,
            "fluctuation": {"root_randomization": 0.5, "top_k": 2, "branch_depth": 3},
            "anchor_routes": {"a1": ["7g7f", "3c3d"], "a2": ["2g2f"]},
        }
        with tempfile.TemporaryDirectory() as tmp:
            plan_path = os.path.join(tmp, "plan.json")
            out_path = os.path.join(tmp, "openings.json")
            with open(plan_path, "w", encoding="utf-8") as fp:
                json.dump(plan, fp)
            self.assertEqual(asp.main(["--plan", plan_path, "--out", out_path]), 0)
            openings = usi_match._load_openings(out_path)
        # match.games = 8 のとき、ペア数は 4 で、CLI の出力の件数と一致する
        usi_match._validate_openings(openings, 4)
        self.assertEqual(len(openings), 4)
        with self.assertRaises(usi_match.ConfigError):
            usi_match._validate_openings(openings, 8)

    def test_load_plan_requires_all_keys(self) -> None:
        with self.assertRaises(ValueError):
            asp.load_plan({"territory_id": "t"})
        with self.assertRaises(ValueError):
            asp.load_plan([1, 2])


class TuneAnchorRatioTest(unittest.TestCase):
    STEP = 0.05
    BOUNDS = (0.3, 0.9)

    def tune(self, current, aw, ag, fw, fg):
        return asp.tune_anchor_ratio(current, aw, ag, fw, fg, step=self.STEP, bounds=self.BOUNDS)

    def test_ratio_moves_toward_the_better_arm_within_bounds(self) -> None:
        # anchor 起点の勝率が高い → 割合を増やす
        self.assertAlmostEqual(self.tune(0.5, 6, 10, 4, 10), 0.55)
        # anchor 起点の勝率が低い → 割合を減らす
        self.assertAlmostEqual(self.tune(0.5, 4, 10, 6, 10), 0.45)
        # 同じ勝率なら変えない
        self.assertAlmostEqual(self.tune(0.5, 5, 10, 5, 10), 0.5)
        # 上限・下限で止まる
        self.assertAlmostEqual(self.tune(0.9, 9, 10, 1, 10), 0.9)
        self.assertAlmostEqual(self.tune(0.3, 1, 10, 9, 10), 0.3)

    def test_ratio_is_kept_when_one_arm_has_no_games(self) -> None:
        self.assertAlmostEqual(self.tune(0.6, 0, 0, 3, 10), 0.6)

    def test_invalid_results_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            self.tune(0.5, 11, 10, 0, 1)
        with self.assertRaises(ValueError):
            asp.tune_anchor_ratio(0.5, 0, 1, 0, 1, step=0.0, bounds=self.BOUNDS)
        with self.assertRaises(ValueError):
            asp.tune_anchor_ratio(0.5, 0, 1, 0, 1, step=self.STEP, bounds=(0.9, 0.3))


if __name__ == "__main__":
    unittest.main()
