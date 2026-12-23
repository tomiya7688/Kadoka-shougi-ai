"""lugl_cycle.py（非 incremental 学習器の再学習サイクルの純粋部分）を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import lugl_cycle  # noqa: E402


# {
#   "責務": {"MeanLearner": "テスト用の学習器。目的値の平均を返すだけで、学習の中身は持たない（本番の学習器ではない）"},
#   "処理": ["fit で受け取った目的値の平均を保持する", "predict は保持した平均を返す"],
#   "フィールド": {"mean": "fit で求めた目的値の平均", "fit_calls": "fit が呼ばれた行数の一覧"},
#   "副作用": {},
#   "エラー": {},
#   "補足": "非 incremental の性質（毎回 fit を全行で呼ぶ）を検査するための試験用の学習器です。"
# }
class MeanLearner:
    def __init__(self) -> None:
        self.mean = None
        self.fit_calls: list[int] = []

    # {
    #   "責務": {"fit": "目的値の平均を求める"},
    #   "処理": ["行数を記録する", "目的値の平均を求める"],
    #   "引数": {"features": "特徴量の配列の一覧", "targets": "目的値の一覧"},
    #   "戻り値": {},
    #   "副作用": {"フィールド": "mean と fit_calls を更新する"},
    #   "エラー": {}
    # }
    def fit(self, features: list, targets: list) -> None:
        self.fit_calls.append(len(features))
        self.mean = sum(targets) / len(targets)

    # {
    #   "責務": {"predict": "各行に平均を返す"},
    #   "処理": ["行数分の平均を並べる"],
    #   "引数": {"features": "特徴量の配列の一覧"},
    #   "戻り値": {"values": "予測値の一覧"},
    #   "副作用": {},
    #   "エラー": {}
    # }
    def predict(self, features: list) -> list:
        return [self.mean for _ in features]


# {
#   "責務": {"make_store": "テスト用に、対局ごとに行を入れた蓄積を作る"},
#   "処理": ["対局 g0 から g{games-1} まで、1局2行ずつ追加する"],
#   "引数": {"games": "対局の数"},
#   "戻り値": {"store": "行を入れた SampleStore"},
#   "副作用": {},
#   "エラー": {}
# }
def make_store(games: int) -> lugl_cycle.SampleStore:
    store = lugl_cycle.SampleStore()
    for g in range(games):
        store.add_game(f"g{g}", [([float(g), 1.0], float(g)), ([float(g), 2.0], float(g) + 0.5)])
    return store


class SampleStoreTest(unittest.TestCase):
    def test_duplicate_game_is_ignored(self) -> None:
        store = lugl_cycle.SampleStore()
        self.assertTrue(store.add_game("a", [([1.0], 0.0)]))
        self.assertFalse(store.add_game("a", [([2.0], 1.0)]))
        self.assertEqual(store.finished_games_total(), 1)
        self.assertEqual(len(store.rows()), 1)

    def test_finished_games_total_counts_distinct_games(self) -> None:
        store = make_store(3)
        self.assertEqual(store.finished_games_total(), 3)
        self.assertEqual(len(store.rows()), 6)

    def test_rejects_non_finite_feature(self) -> None:
        store = lugl_cycle.SampleStore()
        with self.assertRaises(lugl_cycle.CycleError):
            store.add_game("a", [([float("nan")], 0.0)])
        self.assertEqual(store.finished_games_total(), 0)

    def test_rejects_empty_features_and_bool_target(self) -> None:
        store = lugl_cycle.SampleStore()
        with self.assertRaises(lugl_cycle.CycleError):
            store.add_game("a", [([], 0.0)])
        with self.assertRaises(lugl_cycle.CycleError):
            store.add_game("b", [([1.0], True)])

    def test_rejects_feature_dimension_mismatch_without_partial_state(self) -> None:
        store = lugl_cycle.SampleStore()
        store.add_game("a", [([1.0, 2.0], 0.0)])
        with self.assertRaises(lugl_cycle.CycleError):
            store.add_game("b", [([1.0, 2.0], 0.0), ([1.0], 1.0)])
        self.assertEqual(store.finished_games_total(), 1)
        self.assertEqual(len(store.rows()), 1)

    def test_rejects_empty_game_id(self) -> None:
        with self.assertRaises(lugl_cycle.CycleError):
            lugl_cycle.SampleStore().add_game(" ", [([1.0], 0.0)])


class WindowAndSplitTest(unittest.TestCase):
    def test_take_window_returns_latest_in_order(self) -> None:
        store = make_store(5)
        window = lugl_cycle.take_window(store, 4)
        self.assertEqual([r["game_id"] for r in window], ["g3", "g3", "g4", "g4"])

    def test_take_window_returns_all_when_smaller(self) -> None:
        store = make_store(1)
        self.assertEqual(len(lugl_cycle.take_window(store, 100)), 2)

    def test_take_window_rejects_zero_and_bool(self) -> None:
        store = make_store(1)
        for bad in (0, True, 1.5):
            with self.assertRaises(lugl_cycle.CycleError):
                lugl_cycle.take_window(store, bad)

    def test_split_holdout_puts_latest_rows_in_holdout(self) -> None:
        rows = [{"features": [float(i)], "target": float(i)} for i in range(10)]
        train, holdout = lugl_cycle.split_holdout(rows, 0.1)
        self.assertEqual(len(train), 9)
        self.assertEqual(holdout, rows[9:])
        self.assertEqual(set(map(id, train)) & set(map(id, holdout)), set())

    def test_split_holdout_keeps_one_training_row(self) -> None:
        rows = [{"features": [0.0], "target": 0.0}, {"features": [1.0], "target": 1.0}]
        train, holdout = lugl_cycle.split_holdout(rows, 0.99)
        self.assertEqual(len(train), 1)
        self.assertEqual(len(holdout), 1)

    def test_split_holdout_rejects_too_few_rows_and_bad_ratio(self) -> None:
        rows = [{"features": [0.0], "target": 0.0}]
        with self.assertRaises(lugl_cycle.CycleError):
            lugl_cycle.split_holdout(rows, 0.1)
        rows.append({"features": [1.0], "target": 1.0})
        for bad in (0.0, 1.0, -0.1, float("nan"), True, "0.1"):
            with self.assertRaises(lugl_cycle.CycleError):
                lugl_cycle.split_holdout(rows, bad)


class LearnerRegistryTest(unittest.TestCase):
    def test_unknown_kind_explains_missing_backend(self) -> None:
        registry = lugl_cycle.LearnerRegistry()
        with self.assertRaises(lugl_cycle.CycleError) as ctx:
            registry.create("lightgbm", {})
        self.assertIn("#227", str(ctx.exception))

    def test_rejects_none_undecided_and_empty_kind(self) -> None:
        registry = lugl_cycle.LearnerRegistry()
        for bad in ("none", "undecided", "", "  "):
            with self.assertRaises(lugl_cycle.CycleError):
                registry.register(bad, MeanLearner)

    def test_rejects_duplicate_registration(self) -> None:
        registry = lugl_cycle.LearnerRegistry()
        registry.register("mean", lambda params: MeanLearner())
        with self.assertRaises(lugl_cycle.CycleError):
            registry.register("mean", lambda params: MeanLearner())

    def test_rejects_learner_without_fit_or_predict(self) -> None:
        registry = lugl_cycle.LearnerRegistry()
        registry.register("broken", lambda params: object())
        with self.assertRaises(lugl_cycle.CycleError):
            registry.create("broken", {})


class RetrainCycleTest(unittest.TestCase):
    def setUp(self) -> None:
        self.registry = lugl_cycle.LearnerRegistry()
        self.created: list[MeanLearner] = []

        def factory(params: dict) -> MeanLearner:
            learner = MeanLearner()
            self.created.append(learner)
            return learner

        self.registry.register("mean", factory)

    def test_no_trigger_does_not_create_learner(self) -> None:
        store = make_store(3)
        result = lugl_cycle.run_retrain_cycle(
            store, self.registry, 3, "per_game", None, "mean", {}, 100, 0.5
        )
        self.assertFalse(result["trigger"])
        self.assertNotIn("learner", result)
        self.assertEqual(result["finished_games_total"], 3)
        self.assertEqual(self.created, [])

    def test_every_n_triggers_and_fits_on_window(self) -> None:
        store = make_store(10)
        result = lugl_cycle.run_retrain_cycle(
            store, self.registry, 5, "every_n", 5, "mean", {}, 100, 0.5
        )
        self.assertTrue(result["trigger"])
        self.assertEqual(result["finished_games_total"], 10)
        self.assertEqual(result["train_rows"], 10)
        self.assertEqual(len(result["holdout"]), 10)
        self.assertEqual(result["learner_kind"], "mean")

    def test_non_incremental_refits_fresh_learner_on_full_window(self) -> None:
        store = make_store(4)
        first = lugl_cycle.run_retrain_cycle(
            store, self.registry, 0, "per_game", None, "mean", {}, 100, 0.5
        )
        for g in range(4, 6):
            store.add_game(f"g{g}", [([float(g), 1.0], float(g))])
        second = lugl_cycle.run_retrain_cycle(
            store, self.registry, first["finished_games_total"], "per_game", None,
            "mean", {}, 100, 0.5,
        )
        self.assertEqual(len(self.created), 2)
        self.assertIsNot(first["learner"], second["learner"])
        self.assertEqual(self.created[0].fit_calls, [4])
        self.assertEqual(self.created[1].fit_calls, [5])

    def test_window_limits_training_rows(self) -> None:
        store = make_store(10)
        result = lugl_cycle.fit_fresh_learner(store, self.registry, "mean", {}, 6, 0.5)
        # 直近 6 行（g7〜g9）のうち、先頭 3 行（7.0, 7.5, 8.0）を学習に使う。
        self.assertEqual(result["train_rows"], 3)
        self.assertEqual(self.created[-1].fit_calls, [3])
        self.assertAlmostEqual(self.created[-1].mean, 7.5)

    def test_bad_trigger_input_raises_trigger_error(self) -> None:
        from learning_trigger import TriggerError  # noqa: PLC0415

        store = make_store(2)
        with self.assertRaises(TriggerError):
            lugl_cycle.run_retrain_cycle(
                store, self.registry, 0, "every_n", None, "mean", {}, 100, 0.5
            )


if __name__ == "__main__":
    unittest.main()
