"""番犬ヌーヌーの着手選択（Full Engine・fallback 統合、分割 7）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import anchor_selfplay as asp  # noqa: E402
import banken_nunu_territory as bnt  # noqa: E402
import engine as eng  # noqa: E402

TERRITORY = bnt.OpeningTerritory(
    territory_id="t1",
    game_id="shogi",
    ruleset="standard",
    canonical_routes=(("7g7f", "3c3d", "2g2f"),),
    anchor_positions=("A",),
    allowed_variations=(),
    max_opening_ply=4,
)
POLICY = bnt.FamiliarityPolicy()
LEGAL = ("1a1b", "2c2d", "3e3f")


# 常に同じ手を返す偽の MoveSource（呼び出し回数を数える）
class FixedSource:
    def __init__(self, move):
        self.move = move
        self.calls = 0

    def select_move(self, position_id, legal_moves):
        self.calls += 1
        return self.move


def obs_route(position_id="P", distance=1, visits=10, route=("7g7f",)):
    return bnt.Observation(position_id, tuple(route), distance, visits)


class ChooseMoveTest(unittest.TestCase):
    def test_route_prefers_opening(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        choice = eng.choose_move(tracker, obs_route(), LEGAL, FixedSource("1a1b"), None, FixedSource("2c2d"))
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("2c2d", "opening", False))
        self.assertEqual(choice.decision.state, bnt.TerritoryState.ROUTE)

    def test_route_without_opening_uses_specialist(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        choice = eng.choose_move(tracker, obs_route(), LEGAL, FixedSource("1a1b"), None, None)
        self.assertEqual((choice.move, choice.source), ("1a1b", "specialist"))

    def test_illegal_specialist_move_falls_back(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        choice = eng.choose_move(tracker, obs_route(), LEGAL, FixedSource("9z9y"), FixedSource("3e3f"), None)
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("3e3f", "fallback", True))

    def test_in_territory_uses_specialist_at_anchor(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        obs = bnt.Observation("A", ("7g7f", "3c3d"), 0, 10)
        choice = eng.choose_move(tracker, obs, LEGAL, FixedSource("1a1b"), FixedSource("3e3f"), None)
        self.assertEqual((choice.move, choice.source, choice.decision.state), ("1a1b", "specialist", bnt.TerritoryState.IN_TERRITORY))

    def test_out_uses_fallback_only(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        specialist = FixedSource("1a1b")
        choice = eng.choose_move(tracker, bnt.Observation("X", ("1g1f",), 4, 0), LEGAL, specialist, FixedSource("3e3f"), None)
        self.assertEqual((choice.move, choice.source, choice.decision.state), ("3e3f", "fallback", bnt.TerritoryState.OUT_OF_TERRITORY))
        self.assertEqual(specialist.calls, 0)

    def test_out_without_fallback_fails(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        with self.assertRaises(eng.EngineError):
            eng.choose_move(tracker, bnt.Observation("X", ("1g1f",), 4, 0), LEGAL, FixedSource("1a1b"), None, None)

    def test_medium_records_both_candidates(self):
        # 距離 2・visit 10 は score 0.5 で MEDIUM（既定は専門モデルを選ぶ）
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        obs = bnt.Observation("Y", ("1g1f",), 2, 10)
        choice = eng.choose_move(tracker, obs, LEGAL, FixedSource("1a1b"), FixedSource("3e3f"), None)
        self.assertEqual(choice.decision.fallback_comparison, True)
        self.assertEqual(choice.comparison, ("1a1b", "3e3f"))
        self.assertEqual((choice.move, choice.source), ("1a1b", "specialist"))

    def test_medium_can_prefer_fallback(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        obs = bnt.Observation("Y", ("1g1f",), 2, 10)
        choice = eng.choose_move(tracker, obs, LEGAL, FixedSource("1a1b"), FixedSource("3e3f"), None, "fallback")
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("3e3f", "fallback", True))

    def test_high_deviation_keeps_specialist(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        obs = bnt.Observation("Y", ("1g1f",), 0, 10)
        choice = eng.choose_move(tracker, obs, LEGAL, FixedSource("1a1b"), FixedSource("3e3f"), None)
        self.assertEqual((choice.source, choice.decision.state), ("specialist", bnt.TerritoryState.NEAR_TERRITORY))
        self.assertIsNone(choice.comparison)

    def test_empty_legal_moves_and_bad_preference_are_rejected(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        with self.assertRaises(ValueError):
            eng.choose_move(tracker, obs_route(), (), FixedSource("1a1b"), None, None)
        with self.assertRaises(ValueError):
            eng.choose_move(tracker, obs_route(), LEGAL, FixedSource("1a1b"), None, None, "random")

    def test_no_legal_move_anywhere_fails(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        with self.assertRaises(eng.EngineError):
            eng.choose_move(tracker, obs_route(), LEGAL, FixedSource("9z9y"), FixedSource("9z9x"), None)

    def test_route_is_not_restored_after_deviation(self):
        tracker = bnt.TerritoryTracker(TERRITORY, POLICY)
        eng.choose_move(tracker, bnt.Observation("Y", ("1g1f",), 0, 10), LEGAL, FixedSource("1a1b"), None, None)
        with self.assertRaises(RuntimeError):
            eng.choose_move(tracker, obs_route(route=("7g7f",)), LEGAL, FixedSource("1a1b"), None, None)


class ProfileTest(unittest.TestCase):
    def test_top_k_one_or_no_randomization_returns_best(self):
        scores = {"a": 0.2, "b": 0.9, "c": 0.5}
        best_profile = asp.BranchProfile(0.0, 3, 1, 0.0, 5)
        self.assertEqual(eng.select_with_profile(scores, "P", best_profile), "b")
        top1 = asp.BranchProfile(1.0, 1, 1, 0.0, 5)
        self.assertEqual(eng.select_with_profile(scores, "P", top1), "b")

    def test_randomization_is_deterministic_and_stays_in_top_k(self):
        scores = {"a": 0.2, "b": 0.9, "c": 0.5, "d": 0.1}
        profile = asp.BranchProfile(1.0, 2, 1, 0.0, 11)
        first = eng.select_with_profile(scores, "P", profile)
        self.assertEqual(first, eng.select_with_profile(scores, "P", profile))
        self.assertIn(first, ("c",))  # 上位 2 手（b, c）の 2 位だけを選ぶ
        self.assertNotEqual(first, "b")

    def test_bad_scores_are_rejected(self):
        profile = asp.BranchProfile(0.0, 1, 1, 0.0, 0)
        with self.assertRaises(ValueError):
            eng.select_with_profile({}, "P", profile)
        with self.assertRaises(ValueError):
            eng.select_with_profile({"a": float("nan")}, "P", profile)

    def test_profiled_specialist_uses_only_legal_scores(self):
        profile = asp.BranchProfile(0.0, 3, 1, 0.0, 0)
        source = eng.ProfiledSpecialist(lambda pid, legal: {"1a1b": 0.1, "9z9y": 0.9}, profile)
        self.assertEqual(source.select_move("P", LEGAL), "1a1b")
        none_source = eng.ProfiledSpecialist(lambda pid, legal: {"9z9y": 0.9}, profile)
        self.assertIsNone(none_source.select_move("P", LEGAL))


class JobAndEngineTest(unittest.TestCase):
    def test_start_moves_for_job(self):
        config = asp.AnchorSelfplayConfig(territory_id="t1", anchor_ids=("A",), total_games=2, anchor_ratio=0.5)
        jobs = asp.build_generation_plan(config)
        routes = {"A": ["7g7f", "3c3d"]}
        by_kind = {job.kind: job for job in jobs}
        self.assertEqual(eng.start_moves_for_job(by_kind["anchor"], routes), ["7g7f", "3c3d"])
        self.assertIsNone(eng.start_moves_for_job(by_kind["full"], routes))
        with self.assertRaises(ValueError):
            eng.start_moves_for_job(by_kind["anchor"], {})
        with self.assertRaises(ValueError):
            eng.start_moves_for_job(by_kind["anchor"], {"A": []})

    def test_engine_counts_fallback_rate_and_resets_per_game(self):
        engine = eng.BankenNunuEngine(TERRITORY, POLICY, FixedSource("1a1b"), FixedSource("3e3f"), None)
        engine.choose(obs_route(), LEGAL)
        engine.choose(bnt.Observation("X", ("1g1f",), 4, 0), LEGAL)
        self.assertEqual(engine.stats.moves, 2)
        self.assertEqual(engine.stats.fallback_rate(), 0.5)
        self.assertEqual(engine.stats.by_source, {"specialist": 1, "fallback": 1})
        engine.new_game()
        choice = engine.choose(obs_route(route=("7g7f",)), LEGAL)
        self.assertEqual(choice.decision.state, bnt.TerritoryState.ROUTE)
        self.assertEqual(eng.MoveStats().fallback_rate(), 0.0)

    def test_engine_rejects_bad_preference(self):
        with self.assertRaises(ValueError):
            eng.BankenNunuEngine(TERRITORY, POLICY, FixedSource("1a1b"), None, None, "random")


if __name__ == "__main__":
    unittest.main()
