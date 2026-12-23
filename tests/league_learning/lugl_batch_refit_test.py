"""lugl_batch_refit.py の窓・再学習判定・学習器の呼び出しを検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import lugl_batch_refit  # noqa: E402
from lugl_batch_refit import GameBlock, RefitError, TrainingWindow  # noqa: E402


# {
#   "責務": {"FakeLearner": "学習器の口を満たす試験用の代役。学習の中身は持たず、fit の呼び出し回数と受け取った件数を記録する"},
#   "フィールド": {"fit_calls": "fit が呼ばれた回数", "last_size": "直近の fit に渡されたサンプル数", "result": "fit が返す値（None なら失敗の模擬）"},
#   "補足": ["LightGBM 等の実装ではない。依存のない試験用の代役"]
# }
class FakeLearner:
    def __init__(self, result: object = "model") -> None:
        self.fit_calls = 0
        self.last_size = -1
        self.result = result

    # {
    #   "責務": {"fit": "渡されたサンプル数を記録し、設定された結果を返す"},
    #   "処理": ["呼び出し回数を増やす", "サンプル数を記録する", "設定値を返す"],
    #   "引数": {"samples": "窓の全学習サンプル"},
    #   "戻り値": {"model": "設定された結果"},
    #   "副作用": {"FakeLearner": "呼び出し回数と直近のサンプル数を変更する"}
    # }
    def fit(self, samples: list) -> object:
        self.fit_calls += 1
        self.last_size = len(samples)
        return self.result

    # {
    #   "責務": {"predict": "試験用に固定値を返す"},
    #   "処理": ["固定値を返す"],
    #   "引数": {"model": "モデル", "features": "特徴量"},
    #   "戻り値": {"prediction": "固定値 0"}
    # }
    def predict(self, model: object, features: object) -> object:
        return 0


# {
#   "責務": {"block": "試験用の1局ぶんの GameBlock を作る"},
#   "処理": ["対局IDと件数から GameBlock を組み立てる"],
#   "引数": {"game_id": "対局ID", "count": "サンプル数"},
#   "戻り値": {"block": "作った GameBlock"}
# }
def block(game_id: str, count: int) -> GameBlock:
    return GameBlock(game_id, tuple(f"{game_id}-{i}" for i in range(count)))


class TrainingWindowTest(unittest.TestCase):
    # {
    #   "責務": {"test_evicts_whole_oldest_games": "上限を超えると古い対局から丸ごと捨て、対局の途中では切らないことを確認する"},
    #   "処理": ["上限2の窓へ3局を追加する", "最古の対局が捨てられたことを確認する", "残りの件数を確認する"]
    # }
    def test_evicts_whole_oldest_games(self) -> None:
        window = TrainingWindow(max_games=2)
        self.assertEqual(window.append_game(block("g1", 3)), [])
        self.assertEqual(window.append_game(block("g2", 2)), [])
        self.assertEqual(window.append_game(block("g3", 4)), ["g1"])
        self.assertEqual(window.game_count(), 2)
        self.assertEqual(window.sample_count(), 6)
        self.assertEqual(window.flatten(), ["g2-0", "g2-1", "g3-0", "g3-1", "g3-2", "g3-3"])

    # {
    #   "責務": {"test_rejects_duplicate_game_id": "同じ対局IDの二重追加を拒否し、窓の内容が変わらないことを確認する"},
    #   "処理": ["同じIDを2回追加して RefitError を確認する", "件数が増えていないことを確認する"]
    # }
    def test_rejects_duplicate_game_id(self) -> None:
        window = TrainingWindow(max_games=3)
        window.append_game(block("g1", 1))
        with self.assertRaises(RefitError):
            window.append_game(block("g1", 5))
        self.assertEqual(window.sample_count(), 1)

    # {
    #   "責務": {"test_evicted_id_can_return_after_eviction": "捨てられた対局IDは窓から消えるため、後で再び追加できることを確認する"},
    #   "処理": ["上限1で g1 を捨てさせる", "g1 を再追加できることを確認する"]
    # }
    def test_evicted_id_can_return_after_eviction(self) -> None:
        window = TrainingWindow(max_games=1)
        window.append_game(block("g1", 1))
        self.assertEqual(window.append_game(block("g2", 1)), ["g1"])
        self.assertEqual(window.append_game(block("g1", 2)), ["g2"])

    # {
    #   "責務": {"test_rejects_invalid_input": "窓のサイズ・対局ID・型の不正を拒否することを確認する"},
    #   "処理": ["上限0、bool、空IDと非 GameBlock の各失敗を確認する"]
    # }
    def test_rejects_invalid_input(self) -> None:
        for bad in (0, -1, True, 1.5, "2"):
            with self.subTest(max_games=bad), self.assertRaises(RefitError):
                TrainingWindow(max_games=bad)
        window = TrainingWindow(max_games=1)
        with self.assertRaises(RefitError):
            window.append_game(GameBlock("", (1,)))
        with self.assertRaises(RefitError):
            window.append_game("g1")  # type: ignore[arg-type]


class DecideRefitTest(unittest.TestCase):
    # {
    #   "責務": {"test_cadence_and_min_samples": "周期の契機と最低件数の両方を満たしたときだけ再学習することを確認する"},
    #   "処理": ["周期未達は起動しないことを確認する", "周期達成でも件数不足なら起動しないことを確認する", "両方満たせば起動することを確認する"]
    # }
    def test_cadence_and_min_samples(self) -> None:
        not_due = lugl_batch_refit.decide_refit(14, 10, "every_n", 5, 100, 10)
        self.assertFalse(not_due["refit"])
        short = lugl_batch_refit.decide_refit(15, 10, "every_n", 5, 9, 10)
        self.assertFalse(short["refit"])
        self.assertIn("最低 10 件", short["reason"])
        due = lugl_batch_refit.decide_refit(15, 10, "every_n", 5, 10, 10)
        self.assertTrue(due["refit"])

    # {
    #   "責務": {"test_per_game_policy": "per_game では局数が増えた時点で件数条件だけを見ることを確認する"},
    #   "処理": ["局数が増えていない場合は起動しないことを確認する", "局数が増えた場合は起動することを確認する"]
    # }
    def test_per_game_policy(self) -> None:
        self.assertFalse(lugl_batch_refit.decide_refit(10, 10, "per_game", None, 50, 1)["refit"])
        self.assertTrue(lugl_batch_refit.decide_refit(11, 10, "per_game", None, 50, 1)["refit"])

    # {
    #   "責務": {"test_rejects_invalid_arguments": "最低件数・サンプル数・周期の入力不正を拒否することを確認する"},
    #   "処理": ["min_samples の 0 と bool を拒否する", "sample_count の負数を拒否する", "未知の policy を拒否する"]
    # }
    def test_rejects_invalid_arguments(self) -> None:
        with self.assertRaises(RefitError):
            lugl_batch_refit.decide_refit(15, 10, "every_n", 5, 10, 0)
        with self.assertRaises(RefitError):
            lugl_batch_refit.decide_refit(15, 10, "every_n", 5, 10, True)
        with self.assertRaises(ValueError):
            lugl_batch_refit.decide_refit(15, 10, "every_n", 5, -1, 1)
        with self.assertRaises(ValueError):
            lugl_batch_refit.decide_refit(15, 10, "unknown", None, 10, 1)


class RefitIfDueTest(unittest.TestCase):
    # {
    #   "責務": {"test_learner_called_only_when_due": "再学習しない時は学習器を呼ばず、する時だけ窓の全件で1回呼び、累計を進めることを確認する"},
    #   "処理": ["周期未達で fit が呼ばれないことを確認する", "周期達成で窓の全件（件数）を渡して1回呼ばれることを確認する", "累計が今回の値へ進むことを確認する"]
    # }
    def test_learner_called_only_when_due(self) -> None:
        window = TrainingWindow(max_games=5)
        window.append_game(block("g1", 3))
        window.append_game(block("g2", 3))
        learner = FakeLearner()
        skipped = lugl_batch_refit.refit_if_due(window, learner, 11, 10, "every_n", 5, 1)
        self.assertFalse(skipped["refitted"])
        self.assertIsNone(skipped["model"])
        self.assertEqual(skipped["last_refit_total"], 10)
        self.assertEqual(learner.fit_calls, 0)
        done = lugl_batch_refit.refit_if_due(window, learner, 15, 10, "every_n", 5, 1)
        self.assertTrue(done["refitted"])
        self.assertEqual(done["model"], "model")
        self.assertEqual(done["last_refit_total"], 15)
        self.assertEqual(learner.fit_calls, 1)
        self.assertEqual(learner.last_size, 6)

    # {
    #   "責務": {"test_none_model_is_failure": "学習器が None を返した再学習を失敗として扱い、累計を進めないことを確認する"},
    #   "処理": ["None を返す学習器で RefitError を確認する"]
    # }
    def test_none_model_is_failure(self) -> None:
        window = TrainingWindow(max_games=2)
        window.append_game(block("g1", 2))
        with self.assertRaises(RefitError):
            lugl_batch_refit.refit_if_due(window, FakeLearner(result=None), 5, 0, "per_game", None, 1)


if __name__ == "__main__":
    unittest.main()
