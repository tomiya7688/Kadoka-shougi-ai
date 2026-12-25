"""分岐の揺らぎ（branch_fluctuation と usi_match の接続）の検査。偽エンジンだけで完結する。"""

import copy
import json
import os
import random
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "usi_match"))
import usi_match  # noqa: E402
from branch_fluctuation import FluctuationProfile, choose_branch_move  # noqa: E402

sys.path.insert(0, HERE)
from usi_match_test import engine, make_cfg  # noqa: E402

# 偽エンジンの pv 先頭手（fake_usi_engine.POOL と同じ順。手数 n の最善手は POOL[n % 6]）
POOL = ["7g7f", "2g2f", "6i7h", "5i6h", "3g3f", "1g1f"]


# {
#   "責務": {"ValidProfileTest": "揺らぎの設定の検証と、手の選び方を検査する"},
#   "フィールド": {},
#   "処理": ["範囲外・未知・不足の設定を拒否する", "候補の選び方と乱数の決定性を確かめる"]
# }
class ProfileTest(unittest.TestCase):
    # 正しい設定を 1 つ作る
    def good(self, **over):
        d = {"root_randomization": 0.5, "top_k": 3, "branch_depth": 4}
        d.update(over)
        return d

    def test_valid_profile(self):
        p = FluctuationProfile.from_dict(self.good())
        self.assertEqual((p.root_randomization, p.top_k, p.branch_depth), (0.5, 3, 4))
        # 境界値（確率 0・1、top_k 1、branch_depth 0）も許す
        FluctuationProfile.from_dict(self.good(root_randomization=0, top_k=1, branch_depth=0))
        FluctuationProfile.from_dict(self.good(root_randomization=1))

    def test_rejects_bad_values(self):
        bad = [
            {"root_randomization": 1.5},
            {"root_randomization": -0.1},
            {"root_randomization": True},
            {"top_k": 0},
            {"top_k": 2.0},
            {"top_k": False},
            {"branch_depth": -1},
            {"branch_depth": "4"},
        ]
        for over in bad:
            with self.subTest(over=over), self.assertRaises(ValueError):
                FluctuationProfile.from_dict(self.good(**over))

    def test_rejects_unknown_missing_and_non_object(self):
        with self.assertRaises(ValueError):
            FluctuationProfile.from_dict(self.good(extra=1))
        d = self.good()
        del d["top_k"]
        with self.assertRaises(ValueError):
            FluctuationProfile.from_dict(d)
        with self.assertRaises(ValueError):
            FluctuationProfile.from_dict([1, 2, 3])

    def test_choose_returns_best_outside_depth_or_without_randomization(self):
        cands = ["7g7f", "2g2f", "6i7h"]
        rng = random.Random(1)
        # 手数が branch_depth 以上なら乱数を引かず先頭を返す
        p = FluctuationProfile(1.0, 3, 2)
        self.assertEqual(choose_branch_move(cands, rng, p, 2), "7g7f")
        # 確率 0 なら常に先頭
        p0 = FluctuationProfile(0.0, 3, 5)
        for _ in range(50):
            self.assertEqual(choose_branch_move(cands, rng, p0, 0), "7g7f")
        # 候補が無ければ None
        self.assertIsNone(choose_branch_move([], rng, p, 0))

    def test_choose_stays_in_top_k_and_is_deterministic(self):
        cands = ["7g7f", "2g2f", "6i7h", "5i6h"]
        p = FluctuationProfile(1.0, 2, 10)
        rng = random.Random(5)
        draws = [choose_branch_move(cands, rng, p, 0) for _ in range(200)]
        self.assertTrue(set(draws) <= {"7g7f", "2g2f"}, "top_k の外の手が選ばれました")
        self.assertEqual(set(draws), {"7g7f", "2g2f"}, "top_k の中の手が全部は出ませんでした")
        rng2 = random.Random(5)
        again = [choose_branch_move(cands, rng2, p, 0) for _ in range(200)]
        self.assertEqual(draws, again)

    def test_depth_boundary_does_not_consume_rng(self):
        # 手数が branch_depth 以上の時は乱数を引かない（#510。対局の後半で乱数列を消費しないため）
        cands = ["7g7f", "2g2f", "6i7h"]
        p = FluctuationProfile(0.5, 3, 4)
        rng = random.Random(9)
        before = rng.getstate()
        for ply in (4, 5, 100):
            self.assertEqual(choose_branch_move(cands, rng, p, ply), "7g7f")
        self.assertEqual(rng.getstate(), before, "branch_depth 以上で乱数が消費されました")


# {
#   "責務": {"RunnerFluctuationTest": "usi_match の設定検証と対局への接続を検査する"},
#   "フィールド": {},
#   "処理": ["設定検証で不正な揺らぎを拒否する", "揺らぎを入れた対局で、分岐の手数内だけ候補から選ばれることを確かめる"]
# }
class RunnerFluctuationTest(unittest.TestCase):
    # 設定を検証して対局を実行し、各局の結果を返す
    def run_cfg(self, **match):
        cfg = usi_match.validate_config(make_cfg(engine("a"), engine("b"), **match))
        with tempfile.TemporaryDirectory() as d:
            usi_match.run_match(cfg, d, 1)
            with open(os.path.join(d, "games.jsonl"), encoding="utf-8") as f:
                return [json.loads(x) for x in f]

    def test_config_rejects_bad_fluctuation(self):
        bad = [
            "not-an-object",
            {"root_randomization": 0.5, "top_k": 0, "branch_depth": 2},
            {"root_randomization": 0.5, "top_k": 2},
            {"root_randomization": 0.5, "top_k": 2, "branch_depth": 2, "x": 1},
        ]
        for fl in bad:
            with self.subTest(fl=fl):
                cfg = make_cfg(engine("a"), engine("b"), fluctuation=fl)
                with self.assertRaises(usi_match.ConfigError):
                    usi_match.validate_config(copy.deepcopy(cfg))

    def test_config_accepts_fluctuation(self):
        cfg = make_cfg(engine("a"), engine("b"), fluctuation={"root_randomization": 0.5, "top_k": 3, "branch_depth": 2})
        usi_match.validate_config(cfg)

    def test_fluctuation_only_within_branch_depth(self):
        # 開始局面（opening_plies 手）の後の branch_depth 手だけが候補から選ばれる。以後は最善手。
        games = self.run_cfg(games=2, max_plies=12, opening_plies=2, seed=3,
                             fluctuation={"root_randomization": 1.0, "top_k": 3, "branch_depth": 4})
        self.assertEqual(len(games), 2)
        for g in games:
            start = len(g["opening_moves"])
            self.assertEqual(g["plies"], 12)
            for i in range(start, len(g["moves"])):
                ply = i - start
                n = i  # 偽エンジンの最善手は手数 n の POOL[n % 6]
                pool = {POOL[(n + k) % len(POOL)] for k in range(3)}
                if ply < 4:
                    self.assertIn(g["moves"][i], pool)
                else:
                    self.assertEqual(g["moves"][i], POOL[n % len(POOL)])

    def test_no_fluctuation_keeps_best_moves(self):
        games = self.run_cfg(games=2, max_plies=8, opening_plies=2, seed=3)
        for g in games:
            for i in range(len(g["opening_moves"]), len(g["moves"])):
                self.assertEqual(g["moves"][i], POOL[i % len(POOL)])


if __name__ == "__main__":
    unittest.main()
