"""手数上限の局の駒割裁定と、エンジンの温度付き選択を検査する（Issue #316）。"""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

import shogi

import support  # noqa: F401  (tools の import 経路を設定する)

from privileged_distill.student import StudentNet
from yuna.bundle import save_bundle
from yuna.selfplay_samples import adjudicated_result, material_balance
from yuna.shogi_codec import N_IN, POLICY_DIM
from yuna.usi_engine import YunaEngine

WIDTH = 2
DEPTH = 1
# 先手の持ち駒に歩が 1 枚ある局面（駒割 +1）。検証用の固定局面（Issue #316）
BLACK_PAWN_UP = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1"


# {
#   "責務": {"test_material_balance_counts_hand_and_board": "駒割が盤上と持ち駒を含めて数えられることを確認する"},
#   "処理": ["平手は 0 になることを確かめる", "先手の持ち駒の歩 1 枚は +1 になることを確かめる"],
#   "引数": {},
#   "戻り値": {},
#   "補足": "駒の価値は仮の値（Issue #316）"
# }
class MaterialBalanceTest(unittest.TestCase):
    def test_material_balance_counts_hand_and_board(self):
        self.assertEqual(material_balance(shogi.Board()), 0)
        self.assertEqual(material_balance(shogi.Board(BLACK_PAWN_UP)), 1)

    # {
    #   "責務": {"test_max_plies_draw_is_adjudicated_by_material": "手数上限の引き分けだけを駒割で裁定し、他の結果は変えないことを確認する"},
    #   "処理": ["手数上限の引き分けで先手優勢なら、先手側の勝ちになることを確かめる", "平手の引き分けは draw のままにする", "投了などの決着は裁定しない", "adjudicate=False なら生の結果を返す"],
    #   "引数": {},
    #   "戻り値": {},
    #   "補足": "裁定はゲートの勝敗集計には使わない（Issue #316）"
    # }
    def test_max_plies_draw_is_adjudicated_by_material(self):
        board = shogi.Board(BLACK_PAWN_UP)
        black_side = {"result": "draw", "reason": "max_plies", "a_is_black": True}
        white_side = {"result": "draw", "reason": "max_plies", "a_is_black": False}
        self.assertEqual(adjudicated_result(black_side, board), "a_win")
        self.assertEqual(adjudicated_result(white_side, board), "b_win")
        self.assertEqual(adjudicated_result({"result": "draw", "reason": "max_plies", "a_is_black": True}, shogi.Board()), "draw")
        self.assertEqual(adjudicated_result({"result": "a_win", "reason": "resign", "a_is_black": True}, board), "a_win")
        self.assertEqual(adjudicated_result(black_side, board, adjudicate=False), "draw")


# {
#   "責務": {"test_temperature_choice_is_seeded_and_legal": "温度付き選択が種の指定で再現し、常に合法手を返すことを確認する"},
#   "処理": ["同じ種で 2 つのエンジンを作り、同じ局面で同じ手を返すことを確かめる", "温度 0 の時は種に依らず同じ手になることを確かめる", "返った手が合法手であることを確かめる"],
#   "引数": {},
#   "戻り値": {},
#   "補足": "温度 1.0 は仮の値（Issue #316）"
# }
class TemperatureChoiceTest(unittest.TestCase):
    def test_temperature_choice_is_seeded_and_legal(self):
        with tempfile.TemporaryDirectory() as tmp:
            bundle = Path(tmp) / "yuna.bundle"
            save_bundle(bundle, StudentNet(N_IN, POLICY_DIM, WIDTH, DEPTH), N_IN, POLICY_DIM, WIDTH, DEPTH)
            first = YunaEngine(bundle, temperature=1.0, seed=7)
            second = YunaEngine(bundle, temperature=1.0, seed=7)
            picks_a = [first.best_move() for _ in range(5)]
            picks_b = [second.best_move() for _ in range(5)]
            self.assertEqual(picks_a, picks_b)
            legal = {m.usi() for m in shogi.Board().legal_moves}
            for pick in picks_a:
                self.assertIn(pick, legal)
            greedy_a = YunaEngine(bundle, temperature=0.0, seed=1).best_move()
            greedy_b = YunaEngine(bundle, temperature=0.0, seed=99).best_move()
            self.assertEqual(greedy_a, greedy_b)


if __name__ == "__main__":
    unittest.main()
