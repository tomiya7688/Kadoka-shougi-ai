# {"責務": {"モジュール": "砂漠のおてんば姫の継続改善loop（区切り5、#304）の選択・N局の起動・サイクルをunittestで検証する"}}
"""sabaku_otenba loop のテスト。"""

import pathlib
import sys
import unittest

# {"責務": {"path設定": "loop モジュールを repo の tools/sabaku_otenba から読めるようにする"}}
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools" / "sabaku_otenba"))

import loop  # noqa: E402


def _records(players_list):
    # {"責務": {"_records": "対局者の列から GameRecord の列を作る"}, "引数": {"players_list": "各局の対局者集合の列"}, "戻り値": {"records": "GameRecord の列"}}
    return [loop.GameRecord(game_id=f"g{i}", players=frozenset(p)) for i, p in enumerate(players_list)]


class LoopSettingsTest(unittest.TestCase):
    # {"責務": {"LoopSettingsTest": "AI固有設定の範囲検査を確かめる"}}

    def test_defaults_and_string_source(self):
        s = loop.LoopSettings(ai_id="sabaku", data_source="auto")
        self.assertEqual(s.data_source, loop.DataSource.AUTO)
        self.assertEqual(s.train_every_games, 10)

    def test_rejects_invalid_values(self):
        with self.assertRaises(ValueError):
            loop.LoopSettings(ai_id="")
        with self.assertRaises(ValueError):
            loop.LoopSettings(ai_id="a", train_every_games=0)
        with self.assertRaises(ValueError):
            loop.LoopSettings(ai_id="a", mix_ratio=0.0)
        with self.assertRaises(ValueError):
            loop.LoopSettings(ai_id="a", data_source="unknown")


class SelectTest(unittest.TestCase):
    # {"責務": {"SelectTest": "データ元ごとの対局選択を確かめる"}}

    def setUp(self):
        # {"責務": {"setUp": "自分の対局2局とリーグの他の対局8局の記録を作る"}}
        self.records = _records([{"sabaku", "x"}, {"y", "z"}, {"sabaku", "y"}] + [{"x", "y"}] * 7)

    def test_league_all_uses_everything(self):
        s = loop.LoopSettings(ai_id="sabaku", data_source="league_all")
        self.assertEqual(len(loop.select_training_games(self.records, s)), 10)

    def test_own_games_only_own(self):
        s = loop.LoopSettings(ai_id="sabaku", data_source="own_games")
        chosen = loop.select_training_games(self.records, s)
        self.assertEqual({r.game_id for r in chosen}, {"g0", "g2"})

    def test_auto_switches_by_own_count(self):
        s = loop.LoopSettings(ai_id="sabaku", data_source="auto")
        # 自分の対局が AUTO_OWN_MIN_GAMES 未満ならリーグ全体を使う。
        self.assertEqual(len(loop.select_training_games(self.records, s)), 10)
        many = _records([{"sabaku"}] * loop.AUTO_OWN_MIN_GAMES)
        self.assertEqual(len(loop.select_training_games(many, s)), loop.AUTO_OWN_MIN_GAMES)

    def test_mixed_random_is_seeded_and_contains_own(self):
        s = loop.LoopSettings(ai_id="sabaku", data_source="mixed_random", mix_ratio=0.5, seed=3)
        first = loop.select_training_games(self.records, s)
        second = loop.select_training_games(self.records, s)
        self.assertEqual([r.game_id for r in first], [r.game_id for r in second])
        ids = {r.game_id for r in first}
        self.assertTrue({"g0", "g2"} <= ids)
        self.assertEqual(len(ids), 2 + round(8 * 0.5))


class RunLoopTest(unittest.TestCase):
    # {"責務": {"RunLoopTest": "N局ごとの起動と、サイクル数の検査を確かめる"}}

    def test_trains_every_n_games_and_counts_cycles(self):
        s = loop.LoopSettings(ai_id="sabaku", train_every_games=3, data_source="league_all")
        counter = {"n": 0}

        def play(n):
            # {"責務": {"play": "n局の記録を作る（テスト用の対局）"}}
            out = _records([{"sabaku", "x"}] * n)
            for r in out:
                r.game_id = f"{counter['n']}-{r.game_id}"
                counter["n"] += 1
            return out

        trained = []

        def train(chosen):
            # {"責務": {"train": "学習の代わりに使った局数を記録する（テスト用）"}}
            trained.append(len(chosen))
            return len(chosen)

        results = loop.run_loop(s, play, train, cycles=2)
        self.assertEqual(trained, [3, 6])
        self.assertEqual([r.games_used for r in results], [3, 6])
        with self.assertRaises(ValueError):
            loop.run_loop(s, play, train, cycles=0)


if __name__ == "__main__":
    unittest.main()
