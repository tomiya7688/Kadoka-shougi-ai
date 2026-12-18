"""真昼のほうき星（#308）の駒得と玉安全の特徴量、順位の一致（concordance）の単体テスト。

駒得は alpha_beta の MaterialEvaluator、玉安全は KingSafetyEvaluator と同じ値になることを、
開始局面と持ち駒・玉の隣の駒の局面で確かめる。
"""

import sys
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "hirumae_houkiboshi"))

import game_replay as gr  # noqa: E402
import ranking_check as rc  # noqa: E402


class MaterialFeatureTest(unittest.TestCase):
    def test_startpos_material_and_king_are_symmetric(self):
        board = gr.Board.from_sfen_board(gr.STARTPOS_BOARD)
        self.assertEqual(gr._material(board, gr.BLACK), gr._material(board, gr.WHITE))
        self.assertEqual(gr._king_guards(board, gr.BLACK), 2 * gr.KING_GUARD_POINTS)
        feats = gr.state_features(board, gr.BLACK, 0)
        self.assertEqual(len(feats), gr.FEATURE_DIM)
        self.assertAlmostEqual(feats[gr.SIDE_FEATURES * 2 + 1], 0.0)
        self.assertAlmostEqual(feats[gr.SIDE_FEATURES * 2 + 2], 0.0)

    def test_hand_piece_adds_its_value(self):
        board = gr.Board.from_sfen_board(gr.STARTPOS_BOARD)
        base = gr._material(board, gr.BLACK)
        board.hands[gr.BLACK]["R"] += 1
        self.assertEqual(gr._material(board, gr.BLACK) - base, 1000)

    def test_promoted_piece_uses_promoted_value(self):
        board = gr.Board()
        board.squares[(5, 5)] = (gr.BLACK, "R", True)
        board.squares[(5, 9)] = (gr.BLACK, "K", False)
        self.assertEqual(gr._material(board, gr.BLACK), 1200)

    def test_king_guard_counts_only_friendly_neighbours(self):
        board = gr.Board()
        board.squares[(5, 9)] = (gr.BLACK, "K", False)
        board.squares[(4, 9)] = (gr.BLACK, "G", False)
        board.squares[(5, 8)] = (gr.WHITE, "P", False)
        self.assertEqual(gr._king_guards(board, gr.BLACK), gr.KING_GUARD_POINTS)


class ConcordanceTest(unittest.TestCase):
    def test_perfect_and_reverse_orders(self):
        outcome = np.array([1.0, -1.0, 1.0, -1.0])
        self.assertEqual(rc.concordance(np.array([0.9, 0.1, 0.8, 0.2]), outcome), 1.0)
        self.assertEqual(rc.concordance(np.array([0.1, 0.9, 0.2, 0.8]), outcome), 0.0)

    def test_ties_count_half(self):
        outcome = np.array([1.0, -1.0])
        self.assertEqual(rc.concordance(np.array([0.5, 0.5]), outcome), 0.5)

    def test_no_decisive_pairs_returns_none(self):
        self.assertIsNone(rc.concordance(np.array([0.1, 0.2]), np.array([0.0, 0.0])))

    def test_length_mismatch_is_rejected(self):
        with self.assertRaises(rc.RankingError):
            rc.concordance(np.array([0.1]), np.array([1.0, -1.0]))


if __name__ == "__main__":
    unittest.main()
