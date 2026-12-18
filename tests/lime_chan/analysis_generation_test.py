"""analysis.py と generation.py の検査（根本原因、hard-negative、近傍、対称変換、探索、exploiter）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "lime_chan"))

import analysis  # noqa: E402
import generation  # noqa: E402


# 根本原因の判定に使う観測の見本を作る（既定では何の規則にも当たらない）。
def evidence(**overrides) -> analysis.FailureEvidence:
    base = dict(
        actual_move="a",
        shallow_move="a",
        deep_move="a",
        expert_moves={"e1": "a", "e2": "a"},
        confidence=0.1,
        eval_drop_cp=0.0,
        time_used_ratio=0.2,
        ood_score=0.0,
    )
    base.update(overrides)
    return analysis.FailureEvidence(**base)


class RootCauseTest(unittest.TestCase):
    """根本原因の候補と、最初に検出できた悪手を試す。"""

    # 深い探索の手が違うと horizon_search の候補になる。
    def test_horizon_search_candidate(self) -> None:
        tags = [c.tag for c in analysis.root_cause_candidates(evidence(deep_move="b"))]
        self.assertIn("horizon_search", tags)

    # 高確信で誤ると、uncertainty_calibration の候補になる。
    def test_high_confidence_candidate(self) -> None:
        candidates = analysis.root_cause_candidates(evidence(confidence=0.95))
        self.assertEqual(candidates[0].tag, "uncertainty_calibration")

    # 候補が 1 件も無いときは、理由つきの既定候補（evaluation_error）を返す。
    def test_fallback_candidate_when_nothing_matches(self) -> None:
        candidates = analysis.root_cause_candidates(evidence())
        self.assertEqual([c.tag for c in candidates], ["evaluation_error"])
        self.assertEqual(candidates[0].score, 0.0)

    # 同点の候補は分類名の順に並ぶ（決定的）。
    def test_ties_sorted_by_tag_name(self) -> None:
        candidates = analysis.root_cause_candidates(evidence(time_used_ratio=1.0, ood_score=1.0))
        tied = [c.tag for c in candidates if c.score == 1.0]
        self.assertEqual(tied, sorted(tied))

    # 観測の範囲外（確信度が 1 を超える）は拒否する。
    def test_out_of_range_evidence_rejected(self) -> None:
        with self.assertRaises(analysis.AnalysisError):
            evidence(confidence=1.5)

    # 最初の急落の手数を、閾値で求める。閾値未満なら None。
    def test_earliest_detectable_mistake(self) -> None:
        self.assertEqual(analysis.earliest_detectable_mistake([0, 10, -400, -420], 300), 2)
        self.assertIsNone(analysis.earliest_detectable_mistake([0, -10, -20], 300))
        self.assertIsNone(analysis.earliest_detectable_mistake([], 300))
        with self.assertRaises(analysis.AnalysisError):
            analysis.earliest_detectable_mistake([0, float("inf")], 300)

    # 深刻度は上限で頭打ちになる。
    def test_severity_capped(self) -> None:
        self.assertEqual(analysis.severity_from_drop(150, 300), 0.5)
        self.assertEqual(analysis.severity_from_drop(9999, 300), 1.0)
        with self.assertRaises(analysis.AnalysisError):
            analysis.severity_from_drop(-1)


class HardNegativeTest(unittest.TestCase):
    """hard-negative の理由、優先度、並び順を試す。"""

    # 候補 1 件の見本を作る。
    def cand(self, failure_id: str, **overrides) -> analysis.CandidatePosition:
        base = dict(
            failure_id=failure_id,
            margin_cp=500,
            shallow_correct=True,
            deep_correct=True,
            similar_reversed=False,
            disagreement=0.0,
            confidence=0.1,
            was_wrong=False,
            severity=0.1,
        )
        base.update(overrides)
        return analysis.CandidatePosition(**base)

    # 高確信の誤りは最高優先度で、先頭に来る。
    def test_high_confidence_error_first(self) -> None:
        items = analysis.mine_hard_negatives(
            [
                self.cand("close", margin_cp=10),
                self.cand("hc", was_wrong=True, confidence=0.95),
            ]
        )
        self.assertEqual(items[0].failure_id, "hc")
        self.assertEqual(items[0].priority, 4)

    # 理由が 1 つも当たらない候補は捨てる。空の入力は空の結果。
    def test_no_reason_dropped_and_empty_input(self) -> None:
        self.assertEqual(analysis.mine_hard_negatives([self.cand("plain")]), [])
        self.assertEqual(analysis.mine_hard_negatives([]), [])

    # 得点も同じで、失敗 ID の順に並ぶ（同点の決定性）。
    def test_ties_sorted_by_failure_id(self) -> None:
        items = analysis.mine_hard_negatives([self.cand("b", margin_cp=1), self.cand("a", margin_cp=1)])
        self.assertEqual([item.failure_id for item in items], ["a", "b"])

    # top_k で件数を絞り、負の値は拒否する。
    def test_top_k(self) -> None:
        pool = [self.cand("x", margin_cp=1), self.cand("y", margin_cp=1)]
        self.assertEqual(len(analysis.mine_hard_negatives(pool, top_k=1)), 1)
        with self.assertRaises(analysis.AnalysisError):
            analysis.mine_hard_negatives(pool, top_k=-1)


class LegalNeighborTest(unittest.TestCase):
    """合法手による近傍の作り方を、終局・手詰め・上限・重複で試す。"""

    # 状態は数値。手は +1 か +2 の 2 通り。
    def legal(self, state: int) -> list[str]:
        return ["+1", "+2"]

    # 適用は手の数を状態に足す。
    def apply(self, state: int, move: str) -> int:
        return state + int(move)

    # 同じ値は同一判定の文字列にする。
    def key(self, state: int) -> str:
        return str(state)

    # 近傍は合法手の順に作られ、由来に手が残る。
    def test_neighbors_have_provenance(self) -> None:
        variants = generation.legal_neighbors("p", 0, self.legal, self.apply, self.key)
        self.assertEqual([v.move for v in variants], ["+1", "+2"])
        self.assertEqual(variants[0].provenance, "legal_neighbor:+1")

    # 終局の局面からは変種を作らない。
    def test_terminal_gives_no_neighbors(self) -> None:
        variants = generation.legal_neighbors("p", 0, self.legal, self.apply, self.key, is_terminal=lambda s: True)
        self.assertEqual(variants, [])

    # 合法手が無い局面（手詰めなど）は空の一覧を返す。
    def test_no_legal_moves_gives_empty(self) -> None:
        variants = generation.legal_neighbors("p", 0, lambda s: [], self.apply, self.key)
        self.assertEqual(variants, [])

    # 親と同じ局面になる手と、既出の局面は捨てる。
    def test_duplicates_and_self_removed(self) -> None:
        variants = generation.legal_neighbors(
            "p", 0, lambda s: ["+0", "+1", "-1+1"], lambda s, m: s + int(m.split("+")[-1] or 0), self.key
        )
        keys = [v.state_key for v in variants]
        self.assertNotIn("0", keys)
        self.assertEqual(len(keys), len(set(keys)))

    # 上限を超えるときは seed で決まる部分集合になり、同じ seed なら同じ結果。
    def test_limit_is_deterministic_by_seed(self) -> None:
        moves = [f"+{i}" for i in range(1, 9)]
        first = generation.legal_neighbors("p", 0, lambda s: moves, self.apply, self.key, limit=3, seed=7)
        second = generation.legal_neighbors("p", 0, lambda s: moves, self.apply, self.key, limit=3, seed=7)
        self.assertEqual(len(first), 3)
        self.assertEqual([v.move for v in first], [v.move for v in second])

    # 上限 0 は変種を作らない。負の上限は拒否する。
    def test_zero_and_negative_limit(self) -> None:
        self.assertEqual(generation.legal_neighbors("p", 0, self.legal, self.apply, self.key, limit=0), [])
        with self.assertRaises(generation.GenerationError):
            generation.legal_neighbors("p", 0, self.legal, self.apply, self.key, limit=-1)


class SymmetryAndSearchTest(unittest.TestCase):
    """対称変換、敵対度、敗率最大化の探索の予算と取消を試す。"""

    # 合法でない変換は捨て、先後反転のような合法な変換は残す。
    def test_symmetry_keeps_only_legal_distinct(self) -> None:
        transforms = {"flip": lambda s: -s, "bad": lambda s: 999, "same": lambda s: s}
        variants = generation.symmetry_variants("p", 3, transforms, lambda s: s != 999, str)
        self.assertEqual([v.provenance for v in variants], ["symmetry:flip"])

    # 敵対度は範囲内で、後悔・不確実性・敗率が大きいほど高い。
    def test_adversarial_score_bounds_and_monotone(self) -> None:
        low = generation.adversarial_score(0, 0.0, 0.0)
        high = generation.adversarial_score(10_000, 1.0, 1.0)
        self.assertEqual(low, 0.0)
        self.assertEqual(high, 1.0)
        with self.assertRaises(generation.GenerationError):
            generation.adversarial_score(0, 0.0, 0.0, weights={"regret": 0.0})

    # 予算 0 なら評価せず、種が空でも評価しない。
    def test_zero_budget_and_empty_seeds(self) -> None:
        seed = generation.Variant("p", None, 0, "0", "seed")
        result = generation.adversarial_search([seed], lambda v: [], lambda v: 0.5, budget=0)
        self.assertEqual(result.evaluations, 0)
        empty = generation.adversarial_search([], lambda v: [], lambda v: 0.5, budget=5)
        self.assertEqual(empty.evaluations, 0)

    # 予算を超えて評価せず、得点の高い順に結果を返す。同じ入力なら同じ結果。
    def test_budget_respected_and_sorted(self) -> None:
        seed = generation.Variant("p", None, 0, "0", "seed")

        def expand(variant: generation.Variant) -> list[generation.Variant]:
            n = int(variant.state_key)
            return [generation.Variant("p", None, n + k, str(n + k), "x") for k in (1, 2, 3)]

        def score(variant: generation.Variant) -> float:
            return min(1.0, int(variant.state_key) / 10)

        first = generation.adversarial_search([seed], expand, score, budget=4, beam=2)
        second = generation.adversarial_search([seed], expand, score, budget=4, beam=2)
        self.assertEqual(first.evaluations, 4)
        scores = [value for value, _ in first.items]
        self.assertEqual(scores, sorted(scores, reverse=True))
        self.assertEqual([v.state_key for _, v in first.items], [v.state_key for _, v in second.items])

    # 得点が範囲外なら拒否する。
    def test_invalid_score_rejected(self) -> None:
        seed = generation.Variant("p", None, 0, "0", "seed")
        child = generation.Variant("p", None, 1, "1", "x")
        with self.assertRaises(generation.GenerationError):
            generation.adversarial_search([seed], lambda v: [child], lambda v: 2.0, budget=1)


class ExploiterTest(unittest.TestCase):
    """exploiter の仕様（一時的、公式不参加、寿命）を試す。"""

    # 未解決の多いクラスタから、深刻度の高い順に作る。解決済みのクラスタは作らない。
    def test_exploiters_from_open_clusters(self) -> None:
        clusters = [
            {"cluster_id": "c1", "severity": 0.2, "unresolved": 3},
            {"cluster_id": "c2", "severity": 0.9, "unresolved": 1},
            {"cluster_id": "c3", "severity": 1.0, "unresolved": 0},
        ]
        specs = generation.make_exploiters(4, clusters, cycle=10, max_count=5, lifetime=2)
        self.assertEqual([s.source_cluster_id for s in specs], ["c2", "c1"])
        self.assertTrue(all(s.temporary and not s.official_entry for s in specs))
        self.assertEqual(specs[0].target, "lime_chan@v4")
        self.assertEqual(specs[0].expires_after_cycle, 12)

    # 寿命を過ぎた exploiter は使わない。
    def test_expiry(self) -> None:
        spec = generation.make_exploiters(1, [{"cluster_id": "c", "severity": 1, "unresolved": 1}], cycle=0, lifetime=2)[0]
        self.assertFalse(generation.is_expired(spec, 2))
        self.assertTrue(generation.is_expired(spec, 3))


if __name__ == "__main__":
    unittest.main()
