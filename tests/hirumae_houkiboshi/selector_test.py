"""risk_policy.py・selector.py・expert_interface.py の方針選択と着手選択を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/hirumae_houkiboshi を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

from distribution import CategoricalDistribution  # noqa: E402
from expert_interface import ExpertReportError, build_expert_report  # noqa: E402
from risk_policy import (  # noqa: E402
    POLICY_EV,
    POLICY_SAFE,
    POLICY_UPSIDE,
    GameContext,
    RiskPolicyError,
    get_policy,
    select_policy_name,
)
from selector import (  # noqa: E402
    Candidate,
    SelectionCancelled,
    SelectionError,
    extra_search_moves,
    flip_candidates,
    rerank_root,
    select_move,
)


def make_context(advantage: float = 0.0, remaining_ms: int = 5000, **kwargs: object) -> GameContext:
    return GameContext(advantage=advantage, phase="middle", remaining_ms=remaining_ms, **kwargs)  # type: ignore[arg-type]


def dist(support: tuple[float, ...], probs: tuple[float, ...]) -> CategoricalDistribution:
    return CategoricalDistribution(support, probs)


class PolicySelectionTest(unittest.TestCase):
    def test_advantage_and_time_decide_policy(self) -> None:
        self.assertEqual(select_policy_name(make_context(0.5)), POLICY_SAFE)
        self.assertEqual(select_policy_name(make_context(-0.5)), POLICY_UPSIDE)
        self.assertEqual(select_policy_name(make_context(0.0)), POLICY_EV)
        # 残り時間が短いときは、優勢でも期待値方針に固定する。
        self.assertEqual(select_policy_name(make_context(0.5, remaining_ms=10)), POLICY_EV)
        self.assertEqual(
            select_policy_name(make_context(-0.5, objective="ev_only")),
            POLICY_EV,
        )

    def test_invalid_context_is_rejected(self) -> None:
        with self.assertRaises(RiskPolicyError):
            make_context(1.5)
        with self.assertRaises(RiskPolicyError):
            GameContext(advantage=0.0, phase="late", remaining_ms=1)
        with self.assertRaises(RiskPolicyError):
            make_context(0.0, remaining_ms=-1)
        with self.assertRaises(RiskPolicyError):
            make_context(0.0, objective="unknown")

    def test_unknown_policy_is_rejected(self) -> None:
        with self.assertRaises(RiskPolicyError):
            get_policy("default")


class SelectMoveTest(unittest.TestCase):
    def setUp(self) -> None:
        # 期待値は a が最大、b は同じ期待値だが大崩れの下側を持つ。
        self.high_ev_risky = Candidate("a", dist((-1.0, 1.0), (0.3, 0.7)))
        self.stable = Candidate("b", dist((0.2,), (1.0,)))

    def test_empty_and_terminal_are_rejected(self) -> None:
        with self.assertRaises(SelectionError):
            select_move([], make_context())
        with self.assertRaises(SelectionError):
            select_move([self.stable], make_context(terminal=True))

    def test_duplicate_names_are_rejected(self) -> None:
        with self.assertRaises(SelectionError):
            select_move([self.stable, Candidate("b", dist((0.0,), (1.0,)))], make_context())

    def test_proven_win_is_preferred_over_best_value(self) -> None:
        winning = Candidate("w", dist((0.0,), (1.0,)), proven="win")
        result = select_move([self.high_ev_risky, winning], make_context(0.0))
        self.assertEqual(result.move, "w")
        self.assertEqual(result.policy, "forced")

    def test_proven_loss_is_avoided_unless_forced(self) -> None:
        losing = Candidate("l", dist((1.0,), (1.0,)), proven="loss")
        self.assertEqual(select_move([losing, self.stable], make_context()).move, "b")
        self.assertEqual(select_move([losing], make_context()).move, "l")

    def test_safe_policy_prefers_stable_when_expected_values_are_close(self) -> None:
        # volatile の期待値 0.36 は steady の 0.2 より高い。優勢の安全方針では、下側の CVaR と分散の重みで steady が選ばれる。
        steady = Candidate("steady", dist((0.2,), (1.0,)))
        volatile = Candidate("volatile", dist((-1.0, 0.7), (0.2, 0.8)))
        result = select_move([volatile, steady], make_context(0.5), policy_name=POLICY_SAFE)
        self.assertEqual(result.move, "steady")

    def test_ties_choose_first_candidate(self) -> None:
        first = Candidate("x", dist((0.0,), (1.0,)))
        second = Candidate("y", dist((0.0,), (1.0,)))
        self.assertEqual(select_move([first, second], make_context()).move, "x")

    def test_cancel_stops_selection(self) -> None:
        with self.assertRaises(SelectionCancelled):
            select_move([self.stable], make_context(), cancel_check=lambda: True)

    def test_rerank_root_puts_wins_first_and_losses_last(self) -> None:
        winning = Candidate("w", dist((0.0,), (1.0,)), proven="win")
        losing = Candidate("l", dist((0.9,), (1.0,)), proven="loss")
        ranked = rerank_root([losing, self.stable, self.high_ev_risky, winning], make_context())
        self.assertEqual(ranked[0][0], "w")
        self.assertEqual(ranked[-1][0], "l")
        self.assertGreaterEqual(ranked[1][1], ranked[2][1])

    def test_extra_search_and_flip(self) -> None:
        self.assertEqual(extra_search_moves([self.high_ev_risky, self.stable]), ["a"])
        win = Candidate("w", dist((1.0,), (1.0,)), proven="win")
        flipped = flip_candidates([win])
        self.assertEqual(flipped[0].proven, "loss")
        self.assertEqual(flipped[0].distribution.mean(), -1.0)


class ExpertReportTest(unittest.TestCase):
    def test_report_contains_versions_and_metrics(self) -> None:
        candidates = [Candidate("a", dist((-1.0, 1.0), (0.3, 0.7)))]
        report = build_expert_report(candidates, make_context(0.5), "model-v0", "calibration-v0")
        self.assertEqual(report["versions"]["calibration_version"], "calibration-v0")
        self.assertEqual(report["selected_policy"], POLICY_SAFE)
        self.assertEqual(report["moves"][0]["move"], "a")
        self.assertIn("cvar", report["moves"][0])

    def test_report_requires_versions_and_candidates(self) -> None:
        candidates = [Candidate("a", dist((0.0,), (1.0,)))]
        with self.assertRaises(ExpertReportError):
            build_expert_report(candidates, make_context(), "", "calibration-v0")
        with self.assertRaises(ExpertReportError):
            build_expert_report([], make_context(), "model-v0", "calibration-v0")


if __name__ == "__main__":
    unittest.main()
