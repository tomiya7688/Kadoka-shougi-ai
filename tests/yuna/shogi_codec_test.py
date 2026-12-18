"""将棋の入出力（方策の添字・盤面の平面・入力の形）の検査（Issue #316）。"""

from __future__ import annotations

import support  # noqa: F401  (tools の import 経路を設定する)
import unittest

import numpy as np
import shogi

from yuna.shogi_codec import (
    BOARD_DIM,
    DROP_OFFSET,
    N_IN,
    POLICY_DIM,
    PROMOTE_OFFSET,
    board_planes,
    encode_features,
    legal_index_map,
    move_index,
    replay_moves,
)


class ShogiCodecTest(unittest.TestCase):
    # {
    #   "責務": {"test_move_index_is_unique_and_in_range": "全ての合法手に重ならない添字が付き、次元の範囲に入ることを確かめる"},
    #   "処理": ["全升・全成り・全打ちの指し手を作って添字の一意性と範囲を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_move_index_is_unique_and_in_range(self):
        seen = set()
        for frm in range(81):
            for to in range(81):
                if frm == to:
                    continue
                for promo in (False, True):
                    m = shogi.Move(frm, to, promotion=promo)
                    idx = move_index(m)
                    self.assertTrue(0 <= idx < PROMOTE_OFFSET * 2)
                    self.assertNotIn(idx, seen)
                    seen.add(idx)
        for pt in range(1, 8):
            for to in range(81):
                idx = move_index(shogi.Move(None, to, drop_piece_type=pt))
                self.assertTrue(DROP_OFFSET <= idx < POLICY_DIM)
                self.assertNotIn(idx, seen)
                seen.add(idx)

    # {
    #   "責務": {"test_legal_map_matches_board": "平手の合法手 30 手が添字の辞書に全て入ることを確かめる"},
    #   "処理": ["平手の合法手数を数え、添字の辞書の大きさと比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_legal_map_matches_board(self):
        board = shogi.Board()
        self.assertEqual(len(legal_index_map(board)), len(list(board.legal_moves)))

    # {
    #   "責務": {"test_board_planes_count_pieces": "平手の盤上の駒 40 枚が盤面の平面に入ることを確かめる"},
    #   "処理": ["平手の盤面の平面の和を取り、駒の数と比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_board_planes_count_pieces(self):
        planes = board_planes(shogi.Board())
        self.assertEqual(planes.shape, (BOARD_DIM,))
        self.assertEqual(int(planes.sum()), 40)

    # {
    #   "責務": {"test_encode_features_shapes_and_sum": "入力の形と総数が N_IN に一致することを確かめる"},
    #   "処理": ["encode_features の各項目の形を確かめ、合法手マスクの 1 の数を合法手数と比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_encode_features_shapes_and_sum(self):
        board = shogi.Board()
        feats = encode_features(board, [], 0)
        self.assertEqual(feats["board_planes"].shape, (BOARD_DIM,))
        self.assertEqual(feats["legal_mask"].shape, (POLICY_DIM,))
        self.assertEqual(int(feats["legal_mask"].sum()), 30)
        self.assertEqual(feats["move_history"].shape, (8,))
        self.assertEqual(feats["time_budget"].dtype, np.float32)
        total = sum(v.size for v in feats.values())
        self.assertEqual(total, N_IN)

    # {
    #   "責務": {"test_replay_rejects_illegal_move": "合法でない手を含む棋譜が ValueError になることを確かめる"},
    #   "処理": ["平手から 1 手目に不正な手を入れて再生し、例外を確かめる", "正しい手だけなら最後の局面が進むことも確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_replay_rejects_illegal_move(self):
        with self.assertRaises(ValueError):
            replay_moves(["5e5d"])
        steps, final = replay_moves(["7g7f", "3c3d"])
        self.assertEqual(len(steps), 2)
        self.assertEqual(final.move_number, 3)


if __name__ == "__main__":
    unittest.main()
