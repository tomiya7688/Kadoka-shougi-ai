"""search_integration.py・usi_engine.py・expert_adapter.py の探索統合を検査する unittest。

子エンジン（kadoka_usi_engine）が必要な検査は、環境変数 KADOKA_USI_ENGINE（実行ファイルのパス）が
あるときだけ実行する（無ければ skip）。
"""

from __future__ import annotations

import os
import subprocess
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

from game_replay import ReplayError  # noqa: E402
from learner import load_checkpoint  # noqa: E402
from search_integration import (  # noqa: E402
    MATE_SCORE_THRESHOLD,
    CandidateLine,
    IntegrationError,
    PositionTracker,
    choose_with_distributions,
    apply_refined_scores,
    extra_search_targets,
    go_budget,
    go_nodes,
    leaf_features,
    tilt_to_mean,
    with_budget,
    with_nodes,
    parse_candidate_line,
    parse_sfen,
    phase_of,
    remaining_ms_from_go,
)

CHECKPOINT = REPO_ROOT / "tools" / "hirumae_houkiboshi" / "checkpoints" / "distvalue-linear-v1-b6a6fcddf706.json"
ENGINE = os.environ.get("KADOKA_USI_ENGINE")


# {
#   "責務": {"ParseTests": "info multipv 行・sfen・go の語の読み取りを検査する"},
#   "副作用": "なし"
# }
class ParseTests(unittest.TestCase):
    def test_parse_candidate_line(self) -> None:
        line = parse_candidate_line("info multipv 2 depth 3 score cp -40 pv 7g7f 3c3d 2g2f")
        self.assertEqual(line, CandidateLine(2, 3, -40, ("7g7f", "3c3d", "2g2f")))
        self.assertIsNone(parse_candidate_line("info depth 3 nodes 100"))
        self.assertIsNone(parse_candidate_line("bestmove 7g7f"))
        with self.assertRaises(IntegrationError):
            parse_candidate_line("info multipv 1 depth 3 score cp 10 pv")
        with self.assertRaises(IntegrationError):
            parse_candidate_line("info multipv x depth 3 score cp 10 pv 7g7f")

    def test_remaining_ms(self) -> None:
        self.assertEqual(remaining_ms_from_go(["go", "movetime", "500"], "black"), 500)
        self.assertEqual(remaining_ms_from_go(["go", "btime", "3000", "wtime", "9000", "byoyomi", "100"], "white"), 9100)
        self.assertEqual(remaining_ms_from_go(["go", "nodes", "100"], "black"), 60000)

    def test_phase(self) -> None:
        self.assertEqual([phase_of(0), phase_of(50), phase_of(150)], ["opening", "middle", "endgame"])

    def test_sfen_hands_and_side(self) -> None:
        board, mover, ply = parse_sfen("4k4/9/9/9/9/9/9/9/4K4 w 2Pp 11")
        self.assertEqual((mover, ply), ("white", 10))
        self.assertEqual(board.hands["black"]["P"], 2)
        self.assertEqual(board.hands["white"]["P"], 1)
        with self.assertRaises(ReplayError):
            parse_sfen("4k4/9/9/9/9/9/9/9/4K4 x - 1")


# {
#   "責務": {"ExtraSearchTests": "追加探索の対象選びと、予算・評価値の差し替えの部品を検査する"},
#   "副作用": "なし"
# }
class ExtraSearchTests(unittest.TestCase):
    def test_nodes_helpers(self) -> None:
        self.assertEqual(go_nodes(["go", "nodes", "6000"]), 6000)
        self.assertIsNone(go_nodes(["go", "movetime", "100"]))
        self.assertEqual(with_nodes(["go", "nodes", "6000"], 3600), ["go", "nodes", "3600"])
        self.assertEqual(with_nodes(["go", "nodes", "6000"], 0), ["go", "nodes", "1"])

    def test_time_budget_helpers(self) -> None:
        self.assertEqual(go_budget(["go", "byoyomi", "150"]), ("byoyomi", 150))
        self.assertEqual(go_budget(["go", "movetime", "90"]), ("movetime", 90))
        self.assertIsNone(go_budget(["go", "btime", "1000"]))
        self.assertEqual(with_budget(["go", "byoyomi", "150"], 90), ["go", "byoyomi", "90"])
        self.assertIsNone(go_nodes(["go", "byoyomi", "150"]))

    def test_targets_are_top_variance_unproven(self) -> None:
        def detail(move, variance, proven=None):
            return {"move": move, "proven": proven, "metrics": {"variance": variance}}

        details = [detail("a", 0.9), detail("b", 0.1), detail("c", 0.5), detail("d", 0.99, "win"), detail("e", 0.7)]
        self.assertEqual(extra_search_targets(details, 2, 0.25), ["a", "e"])
        self.assertEqual(extra_search_targets(details, 10, 0.25), ["a", "e", "c"])
        self.assertEqual(extra_search_targets([], 3, 0.25), [])

    def test_apply_refined_scores_keeps_pv(self) -> None:
        lines = [CandidateLine(1, 2, 10, ("7g7f", "3c3d")), CandidateLine(2, 2, 5, ("2g2f", "3c3d"))]
        out = apply_refined_scores(lines, {"2g2f": 80})
        self.assertEqual((out[0].score, out[1].score), (10, 80))
        self.assertEqual(out[1].pv, ("2g2f", "3c3d"))


# {
#   "責務": {"TrackerTests": "局面の追跡と読み筋の末端の特徴量を検査する"},
#   "副作用": "なし"
# }
class TrackerTests(unittest.TestCase):
    def test_moves_flip_side(self) -> None:
        tracker = PositionTracker()
        tracker.set_position(["position", "startpos", "moves", "7g7f", "3c3d"])
        self.assertEqual((tracker.mover, tracker.ply), ("black", 2))

    def test_bad_position_keeps_previous(self) -> None:
        tracker = PositionTracker()
        tracker.set_position(["position", "startpos", "moves", "7g7f"])
        with self.assertRaises(ReplayError):
            tracker.set_position(["position", "startpos", "moves", "5e5d"])
        self.assertEqual(tracker.ply, 1)

    def test_leaf_features_do_not_mutate_root(self) -> None:
        tracker = PositionTracker()
        before = dict(tracker.board.squares)
        features, flipped = leaf_features(tracker.board, tracker.mover, tracker.ply, ["7g7f", "3c3d", "2g2f"])
        self.assertTrue(flipped)
        self.assertEqual(before, tracker.board.squares)
        self.assertEqual(features.shape[0], 32)


# {
#   "責務": {"ChooseTests": "候補手への分布の重ね方・margin・詰みの優先・空候補を検査する"},
#   "副作用": "なし"
# }
class ChooseTests(unittest.TestCase):
    def setUp(self) -> None:
        self.model, _ = load_checkpoint(CHECKPOINT)
        self.tracker = PositionTracker()

    def lines(self, scores: list[int]) -> list[CandidateLine]:
        moves = ["7g7f", "2g2f", "6g6f", "5g5f", "9g9f"]
        return [CandidateLine(i + 1, 2, s, (moves[i], "3c3d")) for i, s in enumerate(scores)]

    def test_margin_zero_keeps_scalar_best(self) -> None:
        result = choose_with_distributions(self.model, self.tracker, self.lines([50, 30, 10]), 60000, margin_cp=0)
        self.assertEqual(result.move, "7g7f")
        self.assertFalse(result.deviated)
        self.assertEqual((result.considered, result.total), (1, 3))

    def test_margin_limits_considered_candidates(self) -> None:
        result = choose_with_distributions(self.model, self.tracker, self.lines([50, 30, -200]), 60000, margin_cp=100)
        self.assertEqual(result.considered, 2)
        self.assertIn(result.move, ("7g7f", "2g2f"))
        self.assertEqual(result.chosen_score_cp >= -50, True)

    def test_mate_win_is_forced(self) -> None:
        lines = self.lines([MATE_SCORE_THRESHOLD + 5, 80, 70])
        result = choose_with_distributions(self.model, self.tracker, lines, 60000, margin_cp=1000)
        self.assertEqual(result.move, "7g7f")
        self.assertEqual(result.selection.policy, "forced")

    def test_mate_loss_is_avoided_when_alternative_exists(self) -> None:
        lines = self.lines([20, -MATE_SCORE_THRESHOLD - 5])
        result = choose_with_distributions(self.model, self.tracker, lines, 60000, margin_cp=10**9)
        self.assertEqual(result.move, "7g7f")

    def test_result_is_deterministic(self) -> None:
        first = choose_with_distributions(self.model, self.tracker, self.lines([0, 0]), 60000, margin_cp=0)
        second = choose_with_distributions(self.model, self.tracker, self.lines([0, 0]), 60000, margin_cp=0)
        self.assertEqual(first.move, second.move)
        # 同点なら評価値の降順の安定順序（元の順位）で先の手を選ぶ。
        self.assertEqual(first.move, "7g7f")

    def test_perspective_flips_for_odd_pv(self) -> None:
        # 読み筋が 1 手（末端は相手番）でも 2 手（末端は自分番）でも、期待値は根の手番側の視点で ±1 に収まる。
        one = choose_with_distributions(self.model, self.tracker, [CandidateLine(1, 1, 0, ("7g7f",))], 60000)
        two = choose_with_distributions(self.model, self.tracker, [CandidateLine(1, 2, 0, ("7g7f", "3c3d"))], 60000)
        for result in (one, two):
            mean = result.details[0]["metrics"]["expected_value"]
            self.assertTrue(-1.0 <= mean <= 1.0)

    def test_tilt_matches_target_mean_and_keeps_support(self) -> None:
        import numpy as np

        support = np.linspace(-1.0, 1.0, 9)
        probs = np.full(9, 1.0 / 9.0)
        for target in (-0.9, -0.2, 0.0, 0.5, 0.95, 5.0):
            tilted = tilt_to_mean(support, probs, target)
            self.assertAlmostEqual(float(tilted.sum()), 1.0, places=9)
            self.assertTrue((tilted >= 0).all())
            expected = min(max(target, -0.999), 0.999)
            self.assertAlmostEqual(float(tilted @ support), expected, places=3)

    def test_anchor_pins_expected_value_to_search_score(self) -> None:
        import math

        result = choose_with_distributions(
            self.model, self.tracker, self.lines([200, 100, 0]), 60000, margin_cp=1000, policy="ev", anchor_scale_cp=600.0
        )
        # ev 方針では、期待値が探索の評価値で決まるため、評価値が最大の手を選ぶ。
        self.assertEqual(result.move, "7g7f")
        for detail in result.details:
            self.assertAlmostEqual(detail["metrics"]["expected_value"], math.tanh(detail["score_cp"] / 600.0), places=3)

    def test_equal_scores_keep_engine_order_under_ev(self) -> None:
        # 期待値を探索に合わせると、同じ評価値の候補の点数は数値誤差だけが違う。ev 方針では誤差で順序を入れ替えない。
        lines = [
            CandidateLine(1, 2, 120, ("7g7f", "3c3d")),
            CandidateLine(2, 2, 120, ("2g2f", "8c8d")),
            CandidateLine(3, 2, 120, ("6g6f", "3c3d")),
            CandidateLine(4, 2, 120, ("5g5f", "4a3b")),
        ]
        result = choose_with_distributions(self.model, self.tracker, lines, 60000, margin_cp=0, policy="ev", anchor_scale_cp=600.0)
        self.assertEqual(result.move, "7g7f")
        self.assertFalse(result.deviated)

    def test_errors(self) -> None:
        with self.assertRaises(IntegrationError):
            choose_with_distributions(self.model, self.tracker, [], 60000)
        with self.assertRaises(IntegrationError):
            choose_with_distributions(self.model, self.tracker, self.lines([0]), 60000, anchor_scale_cp=-1.0)
        with self.assertRaises(IntegrationError):
            choose_with_distributions(self.model, self.tracker, self.lines([0]), 60000, margin_cp=-1)
        with self.assertRaises(IntegrationError):
            choose_with_distributions(self.model, self.tracker, self.lines([0]), 60000, policy="nope")


# {
#   "責務": {"EngineTests": "実際の子エンジンと接続した USI エンジンと Expert の動作を検査する"},
#   "副作用": "子エンジンのプロセスを起動する"
# }
@unittest.skipIf(not ENGINE, "KADOKA_USI_ENGINE が未設定のため skip")
class EngineTests(unittest.TestCase):
    def run_usi(self, commands: list[str]) -> list[str]:
        script = REPO_ROOT / "tools" / "hirumae_houkiboshi" / "usi_engine.py"
        completed = subprocess.run(
            [sys.executable, str(script), "--engine", str(ENGINE)],
            input="\n".join(commands) + "\nquit\n",
            capture_output=True,
            text=True,
            timeout=120,
            check=True,
        )
        return completed.stdout.splitlines()

    def test_bestmove_is_legal_and_multipv_is_forwarded(self) -> None:
        lines = self.run_usi(
            ["usi", "isready", "setoption name Depth value 2", "setoption name MultiPV value 3", "position startpos", "go nodes 3000"]
        )
        self.assertIn("usiok", lines)
        self.assertIn("readyok", lines)
        self.assertEqual(len([l for l in lines if l.startswith("info multipv ")]), 3)
        self.assertTrue(lines[-1].startswith("bestmove "))
        self.assertNotEqual(lines[-1], "bestmove resign")

    def test_backup_and_extra_modes_return_legal_moves(self) -> None:
        for extra in (["--mode", "backup"], ["--extra-fraction", "0.4", "--extra-topk", "1"]):
            script = REPO_ROOT / "tools" / "hirumae_houkiboshi" / "usi_engine.py"
            completed = subprocess.run(
                [sys.executable, str(script), "--engine", str(ENGINE), *extra],
                input="isready\nsetoption name Depth value 3\nposition startpos moves 7g7f 3c3d\ngo nodes 3000\nquit\n",
                capture_output=True, text=True, timeout=120, check=True,
            )
            last = completed.stdout.splitlines()[-1]
            self.assertTrue(last.startswith("bestmove ") and last != "bestmove resign", (extra, completed.stdout))

    def test_terminal_position_resigns(self) -> None:
        lines = self.run_usi(["isready", "position sfen 8k/7G1/7L1/9/9/9/9/9/K8 w - 1", "go nodes 100"])
        self.assertEqual(lines[-1], "bestmove resign")

    def test_bad_position_does_not_crash(self) -> None:
        lines = self.run_usi(["isready", "position startpos moves 5e5d", "position startpos", "go nodes 1000"])
        self.assertTrue(lines[-1].startswith("bestmove "))

    def test_expert_report_and_cancel(self) -> None:
        from expert_adapter import ExpertCancelled, HirumaeExpert

        expert = HirumaeExpert(str(ENGINE), CHECKPOINT, {"Depth": 2})
        try:
            report = expert.evaluate(["position", "startpos", "moves", "7g7f", "3c3d"], ["go", "nodes", "3000"])
            self.assertEqual(report["versions"]["model_version"], "distvalue-linear-v1-b6a6fcddf706")
            self.assertTrue(report["moves"])
            self.assertIn(report["selected"]["move"], [m["move"] for m in report["moves"]])
            self.assertEqual(expert.spec()["capability"]["perspective"], "side_to_move")
            with self.assertRaises(ExpertCancelled):
                expert.evaluate(["position", "startpos"], ["go", "nodes", "100"], cancel_check=lambda: True)
            with self.assertRaises(IntegrationError):
                expert.evaluate(["position", "sfen", "8k/7G1/7L1/9/9/9/9/9/K8", "w", "-", "1"], ["go", "nodes", "100"])
        finally:
            expert.close()


if __name__ == "__main__":
    unittest.main()
