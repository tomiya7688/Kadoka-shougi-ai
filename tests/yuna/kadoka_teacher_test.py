"""Kadoka の USI エンジンを教師の専門家にする経路の検査（Issue #316）。

環境変数 KADOKA_USI_ENGINE（kadoka_usi_engine の実行ファイル）が必要です。CMake の yuna_python_test が設定します。
"""

from __future__ import annotations

import support  # noqa: F401  (tools の import 経路を設定する)
import os
import unittest

import shogi

from privileged_distill.teacher import ExpertOutput
from yuna.kadoka_teacher import BEST_MASS, KadokaSearchExpert, TeacherState
from yuna.shogi_codec import POLICY_DIM, legal_index_map


# {
#   "責務": {"engine_path": "環境変数の kadoka_usi_engine のパスを返す"},
#   "処理": ["KADOKA_USI_ENGINE を読む", "無ければ KeyError（テストを飛ばさず、設定漏れを失敗にする）"],
#   "引数": {},
#   "戻り値": {"path": "実行ファイルのパス"}
# }
def engine_path() -> str:
    return os.environ["KADOKA_USI_ENGINE"]


class KadokaTeacherTest(unittest.TestCase):
    # {
    #   "責務": {"test_evaluate_returns_best_mass_policy": "平手の最善手に確信が集まり、方策が合法手だけに立つことを確かめる"},
    #   "処理": ["専門家を作り、平手の状態で評価する", "方策の和・非負・合法手以外が 0・最善手の質量を確かめる", "価値が局の結果と一致することを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_evaluate_returns_best_mass_policy(self):
        expert = KadokaSearchExpert(engine_path(), depth=1, nodes=2000)
        try:
            board = shogi.Board()
            out = expert.evaluate(TeacherState(moves=[], board=board, outcome=0.5), budget=1.0)
            self.assertIsInstance(out, ExpertOutput)
            self.assertEqual(out.policy.shape, (POLICY_DIM,))
            legal = legal_index_map(board)
            self.assertTrue(all(out.policy[i] == 0 for i in range(POLICY_DIM) if i not in legal))
            self.assertAlmostEqual(float(out.policy.sum()), 1.0, places=9)
            self.assertGreaterEqual(float(out.policy[expert.last_best]), BEST_MASS)
            self.assertEqual(out.value, 0.5)
        finally:
            expert.close()

    # {
    #   "責務": {"test_depth_setting_is_accepted": "深さ 3 の専門家も起動し、指し手を返すことを確かめる"},
    #   "処理": ["深さ 3 の専門家で 7g7f の後の局面を評価し、最善手の添字が合法手にあることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_depth_setting_is_accepted(self):
        expert = KadokaSearchExpert(engine_path(), depth=3, nodes=2000)
        try:
            board = shogi.Board()
            board.push(shogi.Move.from_usi("7g7f"))
            out = expert.evaluate(TeacherState(moves=["7g7f"], board=board, outcome=-1.0), budget=1.0)
            self.assertIn(expert.last_best, legal_index_map(board))
            self.assertEqual(out.name, "kadoka_depth3")
        finally:
            expert.close()

    # {
    #   "責務": {"test_zero_depth_rejected": "深さ 0 の専門家が作られないことを確かめる"},
    #   "処理": ["深さ 0 で作り、ValueError を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_zero_depth_rejected(self):
        with self.assertRaises(ValueError):
            KadokaSearchExpert(engine_path(), depth=0)


if __name__ == "__main__":
    unittest.main()
