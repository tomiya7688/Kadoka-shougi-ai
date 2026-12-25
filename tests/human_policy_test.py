"""tools/human_policy の unittest。

責務: 人間同士の棋譜の抽出、着手者本人の棋力による Lv 割当、対局者単位の分割と漏洩検出、一致率の計算を合成データで検証する。
依存: 標準ライブラリのみ。
補足: 実データは使わない。境界値・比率・下限は試験用の値であり、設計で確定した値ではない（仕様不足 #361）。
"""

import math
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "human_policy"))

import human_policy as hp  # noqa: E402

BOUNDARIES = (1000, 1500, 2000)
RATIOS = {"train": 0.8, "validation": 0.1, "benchmark": 0.1}


def make_game(sente_kind="human", gote_kind="human", sente_rating=1200, gote_rating=1700,
              handicap=False, moves=("7g7f", "3c3d", "2g2f")):
    # 試験用の1局。手番は先手から交互に指す前提。
    return {
        "players": {
            "sente": {"kind": sente_kind, "rating": sente_rating, "player_hash": "p_sente"},
            "gote": {"kind": gote_kind, "rating": gote_rating, "player_hash": "p_gote"},
        },
        "handicap": handicap,
        "moves": list(moves),
    }


class FilterTest(unittest.TestCase):
    def test_only_human_vs_human_is_accepted(self):
        games = [
            make_game(),
            make_game(gote_kind="bot"),
            make_game(sente_kind="unknown"),
            make_game(handicap=None),
            make_game(moves=()),
        ]
        accepted, rejected = hp.filter_human_games(games)
        self.assertEqual(len(accepted), 1)
        self.assertEqual(rejected, {"bot_player": 1, "unknown_player_kind": 1,
                                    "handicap_or_unknown": 1, "no_moves": 1})

    def test_missing_rating_is_rejected(self):
        game = make_game()
        game["players"]["gote"]["rating"] = None
        self.assertEqual(hp.rejection_reason(game), "rating_missing")


class BoundaryTest(unittest.TestCase):
    def test_boundaries_must_be_three_ascending_numbers(self):
        for bad in ((1000, 1500), (1500, 1000, 2000), (1000, 1000, 2000), (True, 1500, 2000)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                hp.validate_boundaries(bad)

    def test_assign_level_uses_upper_level_at_boundary(self):
        cases = {999: "lv1", 1000: "lv2", 1499: "lv2", 1500: "lv3", 1999: "lv3", 2000: "lv4"}
        for rating, level in cases.items():
            with self.subTest(rating=rating):
                self.assertEqual(hp.assign_level(rating, BOUNDARIES), level)


class MoveLevelTest(unittest.TestCase):
    def test_each_move_uses_its_mover_rating(self):
        rows = hp.assign_move_levels(make_game(), BOUNDARIES)
        # 先手 1200 → lv2、後手 1700 → lv3。着手者ごとに Lv が変わることを確認する。
        self.assertEqual([r["level"] for r in rows], ["lv2", "lv3", "lv2"])
        self.assertEqual([r["player_hash"] for r in rows], ["p_sente", "p_gote", "p_sente"])

    def test_rejected_game_raises(self):
        with self.assertRaises(ValueError):
            hp.assign_move_levels(make_game(gote_kind="bot"), BOUNDARIES)


class SplitTest(unittest.TestCase):
    def test_split_is_deterministic_and_covers_all_players(self):
        players = [f"player_{i}" for i in range(200)]
        first = hp.assign_player_splits(players, RATIOS, "seed-a")
        second = hp.assign_player_splits(players, RATIOS, "seed-a")
        self.assertEqual(first, second)
        self.assertEqual(set(first), set(players))
        self.assertTrue(set(first.values()) <= set(hp.SPLIT_NAMES))
        self.assertGreater(list(first.values()).count("train"), 100)

    def test_ratios_must_sum_to_one(self):
        with self.assertRaises(ValueError):
            hp.assign_player_splits(["a"], {"train": 0.5, "validation": 0.1, "benchmark": 0.1}, "s")

    def test_cross_split_game_is_excluded(self):
        splits = {"p_sente": "train", "p_gote": "benchmark"}
        self.assertIsNone(hp.assign_game_split(make_game(), splits))
        splits["p_gote"] = "train"
        self.assertEqual(hp.assign_game_split(make_game(), splits), "train")

    def test_leak_detection(self):
        clean = [("train", "a"), ("benchmark", "b")]
        leaky = clean + [("validation", "a")]
        self.assertEqual(hp.find_player_leaks(clean), [])
        self.assertEqual(hp.find_player_leaks(leaky), ["a"])


class EvaluationTest(unittest.TestCase):
    def test_top_k_and_cross_entropy(self):
        probs = {"7g7f": 0.5, "2g2f": 0.3, "6g6f": 0.2}
        result = hp.evaluate_move_predictions(
            [{"probs": probs, "human_move": "2g2f"}], prob_floor=1e-6
        )
        self.assertEqual(result["n"], 1)
        self.assertEqual(result["top_k_recall"], {1: 0.0, 3: 1.0, 5: 1.0})
        self.assertTrue(math.isclose(result["cross_entropy"], -math.log(0.3)))

    def test_human_move_must_be_legal_in_table(self):
        with self.assertRaises(ValueError):
            hp.evaluate_move_predictions(
                [{"probs": {"7g7f": 1.0}, "human_move": "2g2f"}], prob_floor=1e-6
            )

    def test_probability_sum_must_be_one(self):
        with self.assertRaises(ValueError):
            hp.evaluate_move_predictions(
                [{"probs": {"7g7f": 0.4}, "human_move": "7g7f"}], prob_floor=1e-6
            )


if __name__ == "__main__":
    unittest.main()
