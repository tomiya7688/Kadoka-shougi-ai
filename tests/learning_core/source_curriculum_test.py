"""source_curriculum.py の source 配分を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/learning_core を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

from learning_core.source_curriculum import (  # noqa: E402
    ALL_SOURCES,
    SOURCE_EXTERNAL_DATA,
    SOURCE_OLD_GENERATION,
    SOURCE_SELF_PLAY,
    CurriculumPolicy,
    SourceSignals,
    allocate_batch_counts,
    compute_source_distribution,
)

EPS = 1e-9
ZERO = SourceSignals(0.0, 0.0, 0.0, 0.0)


# {
#   "責務": {"make_all": "全 8 source に同じ信号を与えた辞書を作る"},
#   "処理": ["ALL_SOURCES の各名前へ同じ SourceSignals を対応させる"],
#   "引数": {"signals": "全 source に与える信号"},
#   "戻り値": {"table": "source 名から信号への辞書"}
# }
def make_all(signals: SourceSignals) -> dict:
    return {name: signals for name in ALL_SOURCES}


class DistributionTest(unittest.TestCase):
    def test_sums_to_one_and_covers_all_sources(self) -> None:
        dist = compute_source_distribution(make_all(SourceSignals(0.9, 0.2, 0.5, 0.1)))
        self.assertEqual(set(dist), set(ALL_SOURCES))
        self.assertAlmostEqual(sum(dist.values()), 1.0, delta=EPS)

    def test_all_zero_signals_give_uniform_distribution(self) -> None:
        dist = compute_source_distribution(make_all(ZERO))
        for share in dist.values():
            self.assertAlmostEqual(share, 1.0 / len(ALL_SOURCES), delta=EPS)

    def test_weak_source_gets_more_than_strong_source(self) -> None:
        # 他の source に需要を与え、上限に当たらない範囲で弱点の差だけを比べる。
        signals = make_all(SourceSignals(0.5, 0.5, 0.5, 0.5))
        signals[SOURCE_SELF_PLAY] = SourceSignals(0.9, 0.0, 0.0, 0.0)
        signals[SOURCE_OLD_GENERATION] = SourceSignals(0.1, 0.0, 0.0, 0.0)
        dist = compute_source_distribution(signals)
        self.assertGreater(dist[SOURCE_SELF_PLAY], dist[SOURCE_OLD_GENERATION])

    def test_forgetting_signal_raises_share(self) -> None:
        signals = make_all(ZERO)
        signals[SOURCE_OLD_GENERATION] = SourceSignals(0.0, 0.0, 0.0, 1.0)
        dist = compute_source_distribution(signals)
        uniform = 1.0 / len(ALL_SOURCES)
        self.assertGreater(dist[SOURCE_OLD_GENERATION], uniform)


class CoverageAndAuditTest(unittest.TestCase):
    def test_no_source_falls_below_minimum_coverage(self) -> None:
        policy = CurriculumPolicy()
        signals = make_all(ZERO)
        signals[SOURCE_SELF_PLAY] = SourceSignals(1.0, 1.0, 1.0, 1.0)
        dist = compute_source_distribution(signals, policy)
        floor = policy.min_coverage + policy.audit_share / len(ALL_SOURCES)
        for name, share in dist.items():
            self.assertGreaterEqual(share, floor - EPS, name)

    def test_source_with_zero_signal_still_gets_audit_share(self) -> None:
        policy = CurriculumPolicy()
        signals = make_all(SourceSignals(1.0, 1.0, 1.0, 1.0))
        signals[SOURCE_EXTERNAL_DATA] = ZERO
        dist = compute_source_distribution(signals, policy)
        floor = policy.min_coverage + policy.audit_share / len(ALL_SOURCES)
        self.assertGreaterEqual(dist[SOURCE_EXTERNAL_DATA], floor - EPS)

    def test_adaptive_share_is_capped_per_source(self) -> None:
        policy = CurriculumPolicy()
        signals = make_all(ZERO)
        signals[SOURCE_SELF_PLAY] = SourceSignals(1.0, 1.0, 1.0, 1.0)
        dist = compute_source_distribution(signals, policy)
        pool = 1.0 - len(ALL_SOURCES) * policy.min_coverage - policy.audit_share
        ceiling = policy.min_coverage + policy.audit_share / len(ALL_SOURCES) + pool * policy.max_adaptive_ratio
        self.assertLessEqual(dist[SOURCE_SELF_PLAY], ceiling + EPS)

    def test_fewer_sources_are_allowed_and_sum_to_one(self) -> None:
        signals = {
            SOURCE_SELF_PLAY: SourceSignals(0.5, 0.0, 0.0, 0.0),
            SOURCE_EXTERNAL_DATA: SourceSignals(0.0, 0.0, 0.0, 0.0),
        }
        # 件数 2 では上限 0.5 以上が必要（件数 × 上限 ≥ 1）。
        dist = compute_source_distribution(signals, CurriculumPolicy(max_adaptive_ratio=0.5))
        self.assertEqual(set(dist), {SOURCE_SELF_PLAY, SOURCE_EXTERNAL_DATA})
        self.assertAlmostEqual(sum(dist.values()), 1.0, delta=EPS)


class ValidationTest(unittest.TestCase):
    def test_empty_signals_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            compute_source_distribution({})

    def test_unknown_source_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            compute_source_distribution({"unknown_source": ZERO})

    def test_signal_out_of_range_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            SourceSignals(1.5, 0.0, 0.0, 0.0)

    def test_non_finite_signal_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            SourceSignals(float("nan"), 0.0, 0.0, 0.0)

    def test_coverage_larger_than_budget_is_rejected(self) -> None:
        policy = CurriculumPolicy(min_coverage=0.2, audit_share=0.1)
        with self.assertRaises(ValueError):
            compute_source_distribution(make_all(ZERO), policy)

    def test_cap_too_small_for_source_count_is_rejected(self) -> None:
        signals = {
            SOURCE_SELF_PLAY: ZERO,
            SOURCE_EXTERNAL_DATA: ZERO,
        }
        policy = CurriculumPolicy(max_adaptive_ratio=0.4)
        with self.assertRaises(ValueError):
            compute_source_distribution(signals, policy)

    def test_zero_weight_sum_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            CurriculumPolicy(
                weakness_weight=0.0,
                matchup_weight=0.0,
                uncertainty_weight=0.0,
                forgetting_weight=0.0,
            )


# {
#   "責務": {"BatchCountTest": "source 配分を 1 batch の整数件数へ割り振る関数を検査する"},
#   "補足": ["依存: 学習 batch の作成（Issue #263 の学習ループ接続は未実装）"]
# }
class BatchCountTest(unittest.TestCase):
    def test_counts_sum_to_batch_size(self) -> None:
        dist = compute_source_distribution(make_all(SourceSignals(0.9, 0.2, 0.5, 0.1)))
        counts = allocate_batch_counts(dist, 1000)
        self.assertEqual(sum(counts.values()), 1000)
        self.assertEqual(set(counts), set(ALL_SOURCES))

    def test_minimum_coverage_and_audit_give_each_source_a_floor(self) -> None:
        # 最低 coverage 0.02 と監査 0.10 / 8 の合計は各 source 0.0325。1000 件では 32 件以上になる。
        dist = compute_source_distribution(make_all(ZERO))
        counts = allocate_batch_counts(dist, 1000)
        for name in ALL_SOURCES:
            self.assertGreaterEqual(counts[name], 32)

    def test_exact_shares_map_to_exact_counts(self) -> None:
        counts = allocate_batch_counts({SOURCE_SELF_PLAY: 0.5, SOURCE_OLD_GENERATION: 0.25, SOURCE_EXTERNAL_DATA: 0.25}, 4)
        self.assertEqual(counts, {SOURCE_SELF_PLAY: 2, SOURCE_OLD_GENERATION: 1, SOURCE_EXTERNAL_DATA: 1})

    def test_tie_in_remainder_goes_to_earlier_source(self) -> None:
        # 3 等分を 4 件に割ると余り 1 件は ALL_SOURCES で先の source へ行く。
        third = 1.0 / 3.0
        counts = allocate_batch_counts(
            {SOURCE_OLD_GENERATION: third, SOURCE_SELF_PLAY: third, SOURCE_EXTERNAL_DATA: third}, 4
        )
        self.assertEqual(counts, {SOURCE_SELF_PLAY: 2, SOURCE_OLD_GENERATION: 1, SOURCE_EXTERNAL_DATA: 1})

    def test_zero_share_source_gets_zero_count(self) -> None:
        counts = allocate_batch_counts({SOURCE_SELF_PLAY: 1.0, SOURCE_EXTERNAL_DATA: 0.0}, 10)
        self.assertEqual(counts[SOURCE_EXTERNAL_DATA], 0)
        self.assertEqual(counts[SOURCE_SELF_PLAY], 10)

    def test_empty_distribution_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            allocate_batch_counts({}, 10)

    def test_unknown_source_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            allocate_batch_counts({"unknown": 1.0}, 10)

    def test_negative_or_non_finite_share_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            allocate_batch_counts({SOURCE_SELF_PLAY: 1.5, SOURCE_EXTERNAL_DATA: -0.5}, 10)
        with self.assertRaises(ValueError):
            allocate_batch_counts({SOURCE_SELF_PLAY: float("nan"), SOURCE_EXTERNAL_DATA: 1.0}, 10)

    def test_sum_not_one_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            allocate_batch_counts({SOURCE_SELF_PLAY: 0.4, SOURCE_EXTERNAL_DATA: 0.4}, 10)

    def test_invalid_batch_size_is_rejected(self) -> None:
        dist = {SOURCE_SELF_PLAY: 1.0}
        for bad in (0, -3, 2.0, True):
            with self.assertRaises(ValueError):
                allocate_batch_counts(dist, bad)


if __name__ == "__main__":
    unittest.main()
