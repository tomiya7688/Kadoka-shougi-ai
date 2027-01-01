#!/usr/bin/env python3
"""human_game_filter の試験。人間同士の対局だけが残り、識別子が複製されないことを検査する。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "human_policy"))

from human_game_filter import filter_human_games  # noqa: E402


def _record(**overrides):
    # 人間同士の対局を表す基準の記録。テストごとに項目だけ差し替える
    base = {
        "source": "sample_source",
        "game_id": "g-1",
        "player_name_sente": "alice",
        "player_name_gote": "bob",
        "rating_sente": 1500,
        "rating_gote": 1600,
        "strength_system": "sample_rating",
        "is_bot_sente": False,
        "is_bot_gote": False,
        "moves": ["7g7f", "3c3d"],
        "result": "sente_win",
        "time_control": "180+2",
        "date": "2026-03-15",
    }
    base.update(overrides)
    return base


class HumanGameFilterTest(unittest.TestCase):
    def test_keeps_human_only_game_without_identity(self):
        kept, rejected = filter_human_games([_record()])
        self.assertEqual(len(kept), 1)
        game = kept[0]
        # プレイヤー名は HumanGame に複製されない
        self.assertNotIn("player_name_sente", game)
        self.assertNotIn("alice", str(game))
        # game_id は元の値ではなくハッシュになる
        self.assertNotIn("g-1", str(game))
        self.assertEqual(len(game["game_id_hash"]), 64)
        self.assertEqual(game["date_bucket"], "2026-03")
        self.assertTrue(game["human_verified"])
        self.assertEqual(game["player_strength_sente"], 1500)
        self.assertEqual(game["strength_system"], "sample_rating")
        self.assertEqual(sum(rejected.values()), 0)

    def test_rejects_bot_or_ai_player(self):
        kept, rejected = filter_human_games([_record(is_bot_gote=True)])
        self.assertEqual(kept, [])
        self.assertEqual(rejected["bot_or_ai_player"], 1)

    def test_rejects_unknown_bot_flag(self):
        # 人間と確認できない（None）記録は残さない
        kept, rejected = filter_human_games([_record(is_bot_sente=None)])
        self.assertEqual(kept, [])
        self.assertEqual(rejected["bot_flag_unknown"], 1)

    def test_rejects_missing_moves_result_date_and_source(self):
        records = [
            _record(moves=[]),
            _record(result="unknown"),
            _record(date="2026-02-30"),
            _record(date=None),
            _record(source=""),
        ]
        kept, rejected = filter_human_games(records)
        self.assertEqual(kept, [])
        self.assertEqual(rejected["no_moves"], 1)
        self.assertEqual(rejected["invalid_result"], 1)
        self.assertEqual(rejected["invalid_date"], 2)
        self.assertEqual(rejected["missing_source"], 1)

    def test_keeps_missing_rating_as_none(self):
        # rating の境界は後続で決めるため、欠けた rating は None のまま残す
        kept, _ = filter_human_games([_record(rating_gote=None)])
        self.assertEqual(len(kept), 1)
        self.assertIsNone(kept[0]["player_strength_gote"])

    def test_same_source_and_game_id_give_same_hash(self):
        first, _ = filter_human_games([_record()])
        second, _ = filter_human_games([_record(player_name_sente="carol")])
        self.assertEqual(first[0]["game_id_hash"], second[0]["game_id_hash"])

    def test_same_game_id_from_other_source_gives_other_hash(self):
        first, _ = filter_human_games([_record()])
        second, _ = filter_human_games([_record(source="other_source")])
        self.assertNotEqual(first[0]["game_id_hash"], second[0]["game_id_hash"])


if __name__ == "__main__":
    unittest.main()
