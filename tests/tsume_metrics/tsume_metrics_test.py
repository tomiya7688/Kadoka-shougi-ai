"""つめるやつの攻撃 Metrics の検査（#195）。"""

import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "tsume_metrics"))

from tsume_metrics import attack_metrics  # noqa: E402


class AttackMetricsTest(unittest.TestCase):
    def test_unknown_is_excluded_from_denominator(self):
        games = [
            {"result": "a_win", "reason": "win"},
            {"result": "a_win", "reason": "resign"},
            {"result": "b_win", "reason": "win"},
            {"result": "draw", "reason": "max_plies"},
            {"result": "draw", "reason": "crash"},
        ]
        m = attack_metrics(games, "a")
        self.assertEqual(m["decided"], 3)
        self.assertEqual(m["wins"], 2)
        self.assertEqual(m["losses"], 1)
        self.assertEqual(m["unknown"], 2)
        self.assertAlmostEqual(m["conversion_rate"], 2 / 3)
        self.assertEqual(m["win_reasons"], {"win": 1, "resign": 1})
        self.assertEqual(m["verdict"], "判定保留")

    def test_subject_b_and_no_decided_games(self):
        m = attack_metrics([{"result": "b_win", "reason": "win"}], "b", threshold=0.5)
        self.assertEqual(m["wins"], 1)
        # 1 局では Wilson 区間が閾値をまたぐので判定しない。
        self.assertEqual(m["verdict"], "判定保留")
        strong = attack_metrics([{"result": "b_win", "reason": "win"}] * 200, "b", threshold=0.5)
        self.assertEqual(strong["verdict"], "合格")
        empty = attack_metrics([{"result": "draw", "reason": "max_plies"}], "a")
        self.assertIsNone(empty["conversion_rate"])
        self.assertIsNone(empty["wilson_lower"])

    def test_invalid_subject(self):
        with self.assertRaises(ValueError):
            attack_metrics([], "c")


if __name__ == "__main__":
    unittest.main()
