"""forgetting_replay.py の忘却度・選択・再生割合を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import forgetting_replay  # noqa: E402


# {
#   "責務": {"position": "テスト用の局面 1 件を作る"},
#   "処理": ["4 項目を持つ辞書を返す"],
#   "引数": {"position_id": "局面の識別子", "cycles": "最終学習からの経過サイクル数", "best": "過去最高の正答率", "current": "現在の正答率"},
#   "戻り値": {"position": "局面の辞書"},
#   "副作用": {}
# }
def make_position(position_id: str, cycles: int, best: float, current: float) -> dict:
    return {
        "position_id": position_id,
        "cycles_since_trained": cycles,
        "best_accuracy": best,
        "current_accuracy": current,
    }


class ForgettingScoreTest(unittest.TestCase):
    def test_no_drop_scores_zero(self) -> None:
        self.assertEqual(forgetting_replay.forgetting_score(20, 0.9, 0.9), 0.0)
        self.assertEqual(forgetting_replay.forgetting_score(20, 0.5, 0.8), 0.0)

    def test_just_trained_scores_zero(self) -> None:
        self.assertEqual(forgetting_replay.forgetting_score(0, 0.9, 0.1), 0.0)

    def test_drop_is_scaled_by_elapsed_cycles(self) -> None:
        full = forgetting_replay.ELAPSED_FULL_CYCLES
        half = forgetting_replay.forgetting_score(full // 2, 0.9, 0.5)
        self.assertAlmostEqual(half, 0.4 * 0.5)
        self.assertAlmostEqual(forgetting_replay.forgetting_score(full, 0.9, 0.5), 0.4)

    def test_elapsed_factor_is_capped_at_one(self) -> None:
        full = forgetting_replay.ELAPSED_FULL_CYCLES
        self.assertAlmostEqual(forgetting_replay.forgetting_score(full * 5, 1.0, 0.0), 1.0)

    def test_invalid_inputs_raise(self) -> None:
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.forgetting_score(-1, 0.5, 0.4)
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.forgetting_score(True, 0.5, 0.4)
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.forgetting_score(3, 1.2, 0.4)
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.forgetting_score(3, 0.5, float("nan"))


class SelectForgettingPositionsTest(unittest.TestCase):
    def test_previously_correct_now_wrong_is_selected_first(self) -> None:
        positions = [
            make_position("hard", 20, 0.3, 0.1),
            make_position("forgotten", 20, 0.9, 0.3),
            make_position("fine", 20, 0.9, 0.9),
        ]
        # 「hard」は忘却度 0.2、「forgotten」は 0.6。閾値 0.5 で後者だけ残る。
        selected = forgetting_replay.select_forgetting_positions(positions, 5, 0.5)
        self.assertEqual([s["position_id"] for s in selected], ["forgotten"])

    def test_hard_example_alone_is_not_selected(self) -> None:
        # 過去にも正答できなかった局面は低下量が 0 なので選ばれない。
        positions = [make_position(f"h{i}", 50, 0.05, 0.05) for i in range(3)]
        selected = forgetting_replay.select_forgetting_positions(positions, 10, 0.0)
        self.assertEqual(selected, [])

    def test_order_is_by_score_then_id_and_capped(self) -> None:
        positions = [
            make_position("b", 10, 0.9, 0.5),
            make_position("a", 10, 0.9, 0.5),
            make_position("c", 10, 1.0, 0.2),
            make_position("d", 1, 0.9, 0.1),
        ]
        selected = forgetting_replay.select_forgetting_positions(positions, 2, 0.0)
        self.assertEqual([s["position_id"] for s in selected], ["c", "a"])

    def test_threshold_excludes_low_scores(self) -> None:
        positions = [make_position("low", 1, 0.9, 0.8), make_position("high", 10, 0.9, 0.2)]
        selected = forgetting_replay.select_forgetting_positions(positions, 10, 0.2)
        self.assertEqual([s["position_id"] for s in selected], ["high"])

    def test_zero_max_count_selects_nothing(self) -> None:
        positions = [make_position("x", 10, 0.9, 0.1)]
        self.assertEqual(forgetting_replay.select_forgetting_positions(positions, 0, 0.0), [])

    def test_duplicate_position_id_raises(self) -> None:
        positions = [make_position("x", 10, 0.9, 0.1), make_position("x", 10, 0.9, 0.2)]
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.select_forgetting_positions(positions, 5, 0.0)

    def test_missing_key_and_bad_values_raise(self) -> None:
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.select_forgetting_positions([{"position_id": "x"}], 5, 0.0)
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.select_forgetting_positions([make_position("", 1, 0.9, 0.1)], 5, 0.0)
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.select_forgetting_positions([], -1, 0.0)
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.select_forgetting_positions([], 1, 1.5)


class ReplayShareTest(unittest.TestCase):
    def test_share_is_replay_over_total(self) -> None:
        self.assertAlmostEqual(forgetting_replay.replay_share(1, 3, 1.0), 0.25)

    def test_share_is_capped(self) -> None:
        self.assertAlmostEqual(forgetting_replay.replay_share(9, 1, 0.3), 0.3)

    def test_no_replay_gives_zero(self) -> None:
        self.assertEqual(forgetting_replay.replay_share(0, 5, 0.3), 0.0)

    def test_both_counts_zero_raises(self) -> None:
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.replay_share(0, 0, 0.3)

    def test_invalid_inputs_raise(self) -> None:
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.replay_share(-1, 3, 0.3)
        with self.assertRaises(forgetting_replay.ReplayError):
            forgetting_replay.replay_share(1, 3, 2.0)


if __name__ == "__main__":
    unittest.main()
