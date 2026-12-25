"""番犬ヌーヌーの SpecialistModel の共通 I/F と学習の計画値の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import specialist_interface as si  # noqa: E402


# {
#   "責務": {"_FrequencyLike": "fit / select_move / to_dict の契約を満たす最小の専門モデル（検査用）"},
#   "処理": ["局面ごとの着手の出現回数を数える", "最も多い合法手を選ぶ"],
#   "補足": ["将棋の名前を使わず、文字列の局面と着手で検査する"]
# }
class _FrequencyLike:
    def __init__(self) -> None:
        self._counts: dict[str, dict[str, int]] = {}

    def fit(self, samples):
        for position_id, move in samples:
            moves = self._counts.setdefault(position_id, {})
            moves[move] = moves.get(move, 0) + 1

    def select_move(self, position_id, legal_moves):
        moves = self._counts.get(position_id)
        if not moves:
            return None
        legal = [m for m in legal_moves if m in moves]
        if not legal:
            return None
        return max(legal, key=lambda m: moves[m])

    def to_dict(self):
        if not self._counts:
            return None
        return {"counts": self._counts}


# {
#   "責務": {"SpecialistInterfaceTest": "SpecialistModel の契約・学習の計画値・件数の検査を確かめる"},
#   "処理": ["契約を満たすモデルと満たさないものを区別する", "計画値の範囲外を拒否する", "件数の上限を確かめる"],
#   "補足": ["期待値は手計算で書く"]
# }
class SpecialistInterfaceTest(unittest.TestCase):
    # {
    #   "責務": {"test_contract_is_checked": "契約を満たすモデルだけを True と判定する"},
    #   "処理": ["3 つの呼び出し口を持つモデルを確かめる", "select_move だけを持つ対象を確かめる"],
    #   "戻り値": "なし"
    # }
    def test_contract_is_checked(self) -> None:
        self.assertTrue(si.check_specialist(_FrequencyLike()))

        class OnlySelect:
            def select_move(self, position_id, legal_moves):
                return None

        self.assertFalse(si.check_specialist(OnlySelect()))

    # {
    #   "責務": {"test_fit_and_select": "学習後に最頻の合法手を選び、未学習は None を返す"},
    #   "処理": ["a-b を 2 回、a-c を 1 回学習する", "合法手 a-c と a-d から a-c を選ぶ", "未知の局面は None"],
    #   "戻り値": "なし"
    # }
    def test_fit_and_select(self) -> None:
        model = _FrequencyLike()
        model.fit([("p1", "a-b"), ("p1", "a-b"), ("p1", "a-c")])
        self.assertEqual(model.select_move("p1", ["a-c", "a-d"]), "a-c")
        self.assertIsNone(model.select_move("unknown", ["a-b"]))

    # {
    #   "責務": {"test_to_dict_none_before_fit": "未学習の to_dict は None を返し、学習後は辞書を返す"},
    #   "処理": ["学習前は None", "学習後は counts を含む辞書"],
    #   "戻り値": "なし"
    # }
    def test_to_dict_none_before_fit(self) -> None:
        model = _FrequencyLike()
        self.assertIsNone(model.to_dict())
        model.fit([("p1", "a-b")])
        self.assertEqual(model.to_dict(), {"counts": {"p1": {"a-b": 1}}})

    # {
    #   "責務": {"test_plan_defaults_and_validation": "計画値の既定値と範囲外の拒否を確かめる"},
    #   "処理": ["既定は gpu・1 件ずつ", "0 以下の件数と未知の device を拒否する"],
    #   "戻り値": "なし"
    # }
    def test_plan_defaults_and_validation(self) -> None:
        plan = si.SpecialistTrainingPlan()
        self.assertEqual((plan.device, plan.max_parallel_jobs), ("gpu", 1))
        with self.assertRaises(ValueError):
            si.SpecialistTrainingPlan(max_samples=0)
        with self.assertRaises(ValueError):
            si.SpecialistTrainingPlan(max_parallel_jobs=0)
        with self.assertRaises(ValueError):
            si.SpecialistTrainingPlan(device="tpu")

    # {
    #   "責務": {"test_sample_count_limit": "件数が上限以内かを確かめ、負の件数を拒否する"},
    #   "処理": ["上限 10 に対して 10 は True、11 は False", "-1 は ValueError"],
    #   "戻り値": "なし"
    # }
    def test_sample_count_limit(self) -> None:
        plan = si.SpecialistTrainingPlan(max_samples=10)
        self.assertTrue(si.check_sample_count(10, plan))
        self.assertFalse(si.check_sample_count(11, plan))
        with self.assertRaises(ValueError):
            si.check_sample_count(-1, plan)

    # {
    #   "責務": {"test_count_samples": "局面ごとの件数を正しく数える"},
    #   "処理": ["p1 を 2 件、p2 を 1 件含む列を数える"],
    #   "戻り値": "なし"
    # }
    def test_count_samples(self) -> None:
        counts = si.count_samples([("p1", "a"), ("p1", "b"), ("p2", "a")])
        self.assertEqual(dict(counts), {"p1": 2, "p2": 1})


if __name__ == "__main__":
    unittest.main()
