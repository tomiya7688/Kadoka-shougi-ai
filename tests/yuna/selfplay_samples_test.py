"""自己対局の棋譜から教師サンプルを作る経路の検査（Issue #316）。"""

from __future__ import annotations

import support  # noqa: F401  (tools の import 経路を設定する)
import unittest

import numpy as np

from privileged_distill.teacher import ExpertOutput
from yuna.config import yuna_schema
from yuna.pipeline import LEAGUE_PREFIX
from yuna.selfplay_samples import outcome_for_side, samples_from_games
from yuna.shogi_codec import POLICY_DIM, legal_index_map, move_index
from yuna.kadoka_teacher import TeacherState

import shogi


# {
#   "責務": {"FakeExpert": "Kadoka エンジンを使わず、合法手の一様な方策を返す専門家（検査用）"},
#   "処理": ["合法手を一様に並べ、最善手を先頭の合法手にする"],
#   "引数": {"name": "専門家の名前"},
#   "戻り値": {},
#   "フィールド": {"name": "名前", "last_best": "直前の最善手の添字"}
# }
class FakeExpert:
    def __init__(self, name: str) -> None:
        self.name = name
        self.last_best = -1

    # {
    #   "責務": {"evaluate": "合法手を一様にした方策を返す"},
    #   "処理": ["合法手の添字を集め、一様な方策にする", "先頭の合法手を最善手として記録する"],
    #   "引数": {"state": "TeacherState", "budget": "未使用"},
    #   "戻り値": {"output": "ExpertOutput"}
    # }
    def evaluate(self, state: TeacherState, budget: float) -> ExpertOutput:
        legal = sorted(legal_index_map(state.board))
        policy = np.zeros(POLICY_DIM)
        policy[legal] = 1.0 / len(legal)
        self.last_best = legal[0]
        return ExpertOutput(name=self.name, policy=policy, value=float(state.outcome), cost=1.0)


class SelfplaySamplesTest(unittest.TestCase):
    # {
    #   "責務": {"test_outcome_for_side": "局の結果が手番側の視点の値になることを確かめる"},
    #   "処理": ["先手が a の勝ち、後手が a の勝ち、引き分けの各場合で値を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_outcome_for_side(self):
        self.assertEqual(outcome_for_side("a_win", True, True), 1.0)
        self.assertEqual(outcome_for_side("a_win", True, False), -1.0)
        self.assertEqual(outcome_for_side("b_win", True, False), 1.0)
        self.assertEqual(outcome_for_side("draw", False, True), 0.0)
        with self.assertRaises(ValueError):
            outcome_for_side("unknown", True, True)

    # {
    #   "責務": {"test_samples_from_games_builds_own_league_samples": "棋譜 1 局から手数分の教師サンプルができ、検査を通ることを確かめる"},
    #   "処理": ["2 手の棋譜を作り、サンプル数・provenance・検査（validate）・価値の符号を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_samples_from_games_builds_own_league_samples(self):
        game = {"moves": ["7g7f", "3c3d"], "result": "a_win", "a_is_black": True}
        experts = [FakeExpert("fake1"), FakeExpert("fake3")]
        samples = samples_from_games([game], "yuna-main", experts)
        self.assertEqual(len(samples), 2)
        schema = yuna_schema()
        for s in samples:
            s.validate(schema)
            self.assertEqual(s.metadata["provenance"], LEAGUE_PREFIX + "yuna-main")
            self.assertEqual(s.target.soft_policy.shape, (POLICY_DIM,))
        self.assertEqual(samples[0].privileged["game_result"][0], 1.0)
        self.assertEqual(samples[1].privileged["game_result"][0], -1.0)
        self.assertIn(move_index(shogi.Move.from_usi("7g7f")), legal_index_map(shogi.Board()))


if __name__ == "__main__":
    unittest.main()
