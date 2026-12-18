"""学習による方針の選択（D-5）の学習データの選び方と採否の判定の単体テスト（#308）。"""

import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "tools", "hirumae_houkiboshi"))

import policy_dataset as pd  # noqa: E402


class PolicyDatasetTest(unittest.TestCase):
    """学習データの選び方と判定条件を検査する。"""

    def test_game_split_is_deterministic_and_fractional(self):
        """同じ局番号・seed は同じ区分になり、検証の割合がおおむね守られる。"""
        ids = [str(i) for i in range(2000)]
        first = [pd.game_split(i, 308, 0.2) for i in ids]
        second = [pd.game_split(i, 308, 0.2) for i in ids]
        self.assertEqual(first, second)
        ratio = first.count("valid") / len(ids)
        self.assertTrue(0.15 < ratio < 0.25, ratio)

    def test_game_split_rejects_bad_fraction(self):
        """検証の割合が範囲外なら ValueError を送出する。"""
        with self.assertRaises(ValueError):
            pd.game_split("1", 308, 1.5)

    def test_select_games_sources(self):
        """league は全局、self は a の手を持つ局、random_split は区分に合う局を返す。"""
        games = [{"game": i, "a_is_black": True, "moves": []} for i in range(50)]
        self.assertEqual(len(pd.select_games(games, "league")), 50)
        self.assertEqual(len(pd.select_games(games, "self")), 50)
        train = pd.select_games(games, "random_split", split="train")
        valid = pd.select_games(games, "random_split", split="valid")
        self.assertEqual(len(train) + len(valid), 50)
        self.assertFalse({g["game"] for g in train} & {g["game"] for g in valid})

    def test_select_games_rejects_unknown_source(self):
        """未知の source は ValueError を送出する。"""
        with self.assertRaises(ValueError):
            pd.select_games([], "other")

    def test_judgement_requires_all_conditions(self):
        """200 局・得点率 0.52 以上・区間下限 0.5 超の全てを満たす時だけ採る。"""
        self.assertTrue(pd.is_adopted(200, 0.55, 0.51))
        self.assertFalse(pd.is_adopted(100, 0.60, 0.55))
        self.assertFalse(pd.is_adopted(200, 0.51, 0.51))
        self.assertFalse(pd.is_adopted(200, 0.55, 0.5))


if __name__ == "__main__":
    unittest.main()
