"""Core adapter（lime_core_cli）と、Core・USI 対局に接続した測定の流れ（pipeline.py）の検査（Issue #310）。

実行ファイルは、テストの開始時にこのリポジトリを cmake でビルドして使う（環境変数 LIME_CORE_CLI と LIME_USI_ENGINE で既存のものを指定してもよい）。
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "lime_chan"))

import core_adapter  # noqa: E402
import generation  # noqa: E402
import pipeline  # noqa: E402
from core_adapter import CoreAdapter, CoreAdapterError  # noqa: E402
from gate import ABResult, promotion_decision  # noqa: E402
from schema import FailureRecord  # noqa: E402

START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
MIRRORED_START = "lnsgkgsnl/1b5r1/ppppppppp/9/9/9/PPPPPPPPP/1R5B1/LNSGKGSNL b - 1"

CORE_BINARY: str | None = None
ENGINE_BINARY: str | None = None
BUILD_DIR: str | None = None


# {
#   "責務": {"setUpModule": "lime_core_cli と kadoka_usi_engine の実行ファイルを用意する"},
#   "処理": ["環境変数に既存の実行ファイルがあれば使う", "無ければこのリポジトリを cmake でビルドする（一時ディレクトリ）"],
#   "副作用": ["一時ディレクトリにビルドの成果物を作る（tearDownModule で消す）"],
#   "エラー": {"unittest.SkipTest": "使わない（ビルドに失敗したらテストは失敗させる）"}
# }
def setUpModule() -> None:
    global CORE_BINARY, ENGINE_BINARY, BUILD_DIR
    CORE_BINARY = os.environ.get("LIME_CORE_CLI")
    ENGINE_BINARY = os.environ.get("LIME_USI_ENGINE")
    if CORE_BINARY and ENGINE_BINARY:
        return
    BUILD_DIR = tempfile.mkdtemp(prefix="lime-core-build-")
    subprocess.run(["cmake", "-S", str(REPO_ROOT), "-B", BUILD_DIR, "-DCMAKE_BUILD_TYPE=Release"], check=True, capture_output=True)
    subprocess.run(
        ["cmake", "--build", BUILD_DIR, "--target", "lime_core_cli", "kadoka_usi_engine", "-j4"],
        check=True,
        capture_output=True,
    )
    CORE_BINARY = str(Path(BUILD_DIR) / "lime_core_cli")
    ENGINE_BINARY = str(Path(BUILD_DIR) / "kadoka_usi_engine")


# {
#   "責務": {"tearDownModule": "setUpModule で作った一時ディレクトリを消す"},
#   "副作用": ["一時ディレクトリを削除する"]
# }
def tearDownModule() -> None:
    if BUILD_DIR:
        shutil.rmtree(BUILD_DIR, ignore_errors=True)


class MirrorTest(unittest.TestCase):
    def test_startpos_mirror_swaps_rook_and_bishop(self) -> None:
        self.assertEqual(core_adapter.mirror_sfen(START), MIRRORED_START)

    def test_mirror_twice_is_identity(self) -> None:
        self.assertEqual(core_adapter.mirror_sfen(core_adapter.mirror_sfen(START)), START)

    def test_promoted_piece_and_gaps_are_kept(self) -> None:
        sfen = "4k4/9/9/9/+P8/9/9/9/4K4 w 2P 7"
        self.assertEqual(core_adapter.mirror_sfen(sfen), "4k4/9/9/9/8+P/9/9/9/4K4 w 2P 7")

    def test_wrong_rank_count_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            core_adapter.mirror_sfen("4k4/9/9 b - 1")

    def test_sfen_position_id_drops_ply(self) -> None:
        self.assertEqual(core_adapter.sfen_position_id(START), START.rsplit(" ", 1)[0])


class CoreAdapterTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.core = CoreAdapter(CORE_BINARY)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.core.close()

    def test_startpos_has_thirty_legal_moves_sorted(self) -> None:
        moves = self.core.legal_moves(START)
        self.assertEqual(len(moves), 30)
        self.assertEqual(moves, sorted(moves))
        self.assertIn("7g7f", moves)

    def test_apply_legal_move_gives_next_position(self) -> None:
        child = self.core.apply(START, "7g7f")
        self.assertEqual(child, "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2")

    def test_illegal_move_is_an_error(self) -> None:
        with self.assertRaises(CoreAdapterError):
            self.core.apply(START, "1a1a")

    def test_startpos_is_ongoing(self) -> None:
        self.assertEqual(self.core.terminal(START), "ongoing")
        self.assertFalse(self.core.is_terminal(START))

    def test_bad_sfen_is_reported_and_check_is_false(self) -> None:
        with self.assertRaises(CoreAdapterError):
            self.core.legal_moves("bad sfen")
        self.assertFalse(self.core.check("bad sfen"))
        self.assertTrue(self.core.check(START))

    def test_search_returns_a_legal_move_and_depth(self) -> None:
        probe = self.core.search(START, 2, 20000)
        self.assertIn(probe.bestmove, self.core.legal_moves(START))
        self.assertEqual(probe.depth_reached, 2)
        self.assertGreater(probe.nodes, 0)

    def test_search_is_deterministic(self) -> None:
        self.assertEqual(self.core.search(START, 2, 5000), self.core.search(START, 2, 5000))

    def test_search_rejects_zero_budget(self) -> None:
        with self.assertRaises(CoreAdapterError):
            self.core.search(START, 0, 100)

    def test_missing_binary_is_an_adapter_error(self) -> None:
        with self.assertRaises(CoreAdapterError):
            CoreAdapter("/nonexistent/lime_core_cli")


class AdversarialTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.core = CoreAdapter(CORE_BINARY)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.core.close()

    def test_legal_neighbors_are_bounded_and_unique(self) -> None:
        variants = generation.legal_neighbors(
            "p0", START, self.core.legal_moves, self.core.apply, core_adapter.sfen_position_id, is_terminal=self.core.is_terminal, limit=5, seed=3
        )
        self.assertLessEqual(len(variants), 5)
        keys = [variant.state_key for variant in variants]
        self.assertEqual(len(keys), len(set(keys)))
        self.assertNotIn(core_adapter.sfen_position_id(START), keys)

    def test_budget_zero_evaluates_nothing(self) -> None:
        result = pipeline.generate_adversarial(self.core, "f0", START, budget=0, beam=2, seed=1, nodes=2000)
        self.assertEqual(result.evaluations, 0)
        self.assertEqual(result.items, ())

    def test_budget_is_respected_and_scores_are_in_range(self) -> None:
        result = pipeline.generate_adversarial(self.core, "f0", START, budget=6, beam=2, seed=1, nodes=2000)
        self.assertLessEqual(result.evaluations, 6)
        self.assertGreater(result.evaluations, 0)
        for score, _variant in result.items:
            self.assertTrue(0.0 <= score <= 1.0)

    def test_same_seed_gives_same_result(self) -> None:
        first = pipeline.generate_adversarial(self.core, "f0", START, budget=5, beam=2, seed=7, nodes=2000)
        second = pipeline.generate_adversarial(self.core, "f0", START, budget=5, beam=2, seed=7, nodes=2000)
        self.assertEqual([(s, v.state_key) for s, v in first.items], [(s, v.state_key) for s, v in second.items])

    def test_loss_probability_is_bounded_and_monotone(self) -> None:
        self.assertAlmostEqual(pipeline.loss_probability(0), 0.5)
        self.assertLess(pipeline.loss_probability(400), pipeline.loss_probability(-400))
        self.assertEqual(pipeline.loss_probability(10**9), 0.0)
        self.assertEqual(pipeline.loss_probability(-(10**9)), 1.0)

    def test_random_positions_are_legal_and_counted(self) -> None:
        positions = pipeline.random_positions(self.core, START, 3, 4, seed=5)
        self.assertEqual(len(positions), 3)
        for played, sfen in positions:
            self.assertTrue(0 <= played <= 4)
            self.assertTrue(self.core.check(sfen))


class MiningAndRetestTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.core = CoreAdapter(CORE_BINARY)
        cls.positions = pipeline.random_positions(cls.core, START, 30, 10, seed=11)
        cls.records = pipeline.mine_failures(cls.core, cls.positions, nodes=10000)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.core.close()

    def test_mined_records_are_valid_failure_records(self) -> None:
        for record in self.records:
            self.assertIsInstance(record, FailureRecord)
            self.assertNotIn(record.actual_move, record.stronger_alternatives)
            self.assertIn(record.split, ("training", "heldout", "regression"))
            self.assertEqual(record.status, "unresolved")
            self.assertTrue(0.0 <= record.severity <= 1.0)
            self.assertTrue(0.0 <= record.confidence_at_failure <= 1.0)

    def test_split_is_deterministic_per_parent(self) -> None:
        self.assertEqual(pipeline.split_of("mined-abc"), pipeline.split_of("mined-abc"))
        self.assertIn(pipeline.split_of("x"), ("training", "heldout", "regression"))

    def test_failure_rate_bounds_and_empty(self) -> None:
        shallow = pipeline.EngineSetting("d1", 1, "material=1,king_safety=1")
        self.assertIsNone(pipeline.failure_rate(self.core, [], shallow))
        if self.records:
            rate = pipeline.failure_rate(self.core, self.records, shallow, nodes=10000)
            self.assertTrue(0.0 <= rate <= 1.0)
            # 採掘した局面の基準（浅い探索）は、採掘の時の手を必ず選ぶ（同じ設定・同じノード上限）。
            self.assertEqual(rate, 1.0)


class MatchTest(unittest.TestCase):
    def test_match_config_gives_both_engines_the_same_node_budget(self) -> None:
        candidate = pipeline.EngineSetting("c", 3, "material=1,king_safety=1")
        baseline = pipeline.EngineSetting("b", 1, "material=1,king_safety=1")
        config = pipeline.build_match_config("/bin/engine", candidate, baseline, games=4, nodes=777, seed=2)
        self.assertEqual(config["match"]["go"], {"nodes": 777})
        self.assertEqual(config["engines"]["a"]["options"], {"Depth": 3, "EvalTerms": "material=1,king_safety=1"})
        self.assertEqual(config["engines"]["b"]["options"]["Depth"], 1)

    def test_ab_from_summary_and_win_rate(self) -> None:
        summary = {"games": 4, "a_win": 2, "b_win": 1, "draw": 1, "score": 0.625}
        ab = pipeline.ab_from_summary(summary, nodes=500)
        self.assertEqual((ab.candidate_wins, ab.draws, ab.games), (2, 1, 4))
        self.assertEqual(ab.candidate_compute, ab.baseline_compute)
        self.assertEqual(pipeline.league_win_rate(summary), 0.625)

    def test_small_real_match_runs_and_summarizes(self) -> None:
        candidate = pipeline.EngineSetting("c", 2, "material=1,king_safety=1")
        baseline = pipeline.EngineSetting("b", 1, "material=1,king_safety=1")
        config = pipeline.build_match_config(ENGINE_BINARY, candidate, baseline, games=2, nodes=2000, seed=3)
        config["match"]["max_plies"] = 12
        out = Path(tempfile.mkdtemp(prefix="lime-match-"))
        try:
            summary = pipeline.run_match(config, out, REPO_ROOT / "tools" / "usi_match" / "usi_match.py")
        finally:
            shutil.rmtree(out, ignore_errors=True)
        self.assertEqual(summary["games"], 2)
        self.assertEqual(summary["a_win"] + summary["b_win"] + summary["draw"], 2)
        self.assertTrue(0.0 <= pipeline.league_win_rate(summary) <= 1.0)


class GateWiringTest(unittest.TestCase):
    def test_none_sets_are_left_out_so_gate_reports_undetermined(self) -> None:
        candidate = {"training_adversarial": 0.9, "heldout_mutation": None, "old_regression": 1.0, "normal_league": 0.6, "unseen_opponent": 0.6}
        baseline = {"training_adversarial": 0.5, "heldout_mutation": 0.5, "old_regression": 1.0, "normal_league": 0.5, "unseen_opponent": 0.5}
        results = pipeline.set_results(candidate, baseline)
        self.assertNotIn("heldout_mutation", [item.name for item in results])
        decision = promotion_decision(results, ABResult(60, 0, 100, 500.0, 500.0))
        self.assertEqual(decision["decision"], "reject")
        self.assertIn("判定不能", decision["reasons"][0])

    def test_training_is_reported_as_not_connected(self) -> None:
        with self.assertRaises(pipeline.PipelineError):
            pipeline.train_not_connected({"general_replay": 26})


if __name__ == "__main__":
    unittest.main()
