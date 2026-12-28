"""泉のクリスタルスライムの探索・モード・自己対局・再評価・昇格・計測・表示の検査（#397、CPU の小さな設定だけ）。

Core（#217）の代わりに、固定の合法手を持つ試験用の局面を使う。
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
import torch

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

from crystal_slime import benchmark, dashboard, modes, promotion, reanalysis, reference, selfplay  # noqa: E402
from crystal_slime import model as cm  # noqa: E402
from crystal_slime import train as ct  # noqa: E402
from crystal_slime.ports import SearchBudget  # noqa: E402
from crystal_slime.puct import CrystalEvaluator, PuctSearch  # noqa: E402

START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
MOVES = ["7g7f", "2g2f", "2h2i"]


# {
#   "責務": {"ToyCore": "試験用の Core。状態は指し手の組。win_move を指すと指した側の勝ち、limit 手で引き分け"},
#   "フィールド": {"win_move": "勝ちになる手（None はなし）", "limit": "引き分けになる手数"}
# }
class ToyCore:
    # {"責務": {"__init__": "条件を持つ"}, "処理": ["保存する"], "引数": {"win_move": "勝ちの手", "limit": "手数"}, "戻り値": []}
    def __init__(self, win_move=None, limit=4):
        self.win_move, self.limit = win_move, limit

    # {"責務": {"sfen": "手数の偶奇で手番を変えた SFEN"}, "処理": ["手番を置き換える"], "引数": {"state": "指し手の組"}, "戻り値": {"sfen": "SFEN"}}
    def sfen(self, state):
        return START if len(state) % 2 == 0 else START.replace(" b ", " w ")

    # {"責務": {"legal_moves": "固定の合法手"}, "処理": ["固定の一覧を返す"], "引数": {"state": "状態"}, "戻り値": {"moves": "USI の列"}}
    def legal_moves(self, state):
        return MOVES

    # {"責務": {"apply": "手を足した状態"}, "処理": ["組に足す"], "引数": {"state": "状態", "move": "手"}, "戻り値": {"state": "新しい状態"}}
    def apply(self, state, move):
        return state + (move,)

    # {"責務": {"outcome": "手番側から見た終局"}, "処理": ["直前が勝ちの手なら手番側の負け", "上限なら引き分け"], "引数": {"state": "状態"}, "戻り値": {"outcome": "結果か None"}}
    def outcome(self, state):
        if state and state[-1] == self.win_move:
            return "loss"
        return "draw" if len(state) >= self.limit else None


# {"責務": {"Uniform": "一様な事前確率と価値 0 の評価器"}, "フィールド": []}
class Uniform:
    # {"責務": {"evaluate": "一様に返す"}, "処理": ["確率を等分する"], "引数": {"sfen": "局面", "legal": "合法手"}, "戻り値": {"priors": "確率", "value": "0"}}
    def evaluate(self, sfen, legal):
        return [1 / len(legal)] * len(legal), 0.0


# {"責務": {"Runner": "決まった勝敗を返す対局の代役"}, "フィールド": {"score": "(勝, 分, 負)"}}
class Runner:
    # {"責務": {"__init__": "勝敗を持つ"}, "処理": ["保存する"], "引数": {"score": "(勝, 分, 負)"}, "戻り値": []}
    def __init__(self, score):
        self.score = score

    # {"責務": {"play": "固定の勝敗を返す"}, "処理": ["保存値を返す"], "引数": {"candidate": "候補", "opponent": "相手", "games": "局数", "seed": "種"}, "戻り値": {"score": "勝敗"}}
    def play(self, candidate, opponent, games, seed):
        return self.score


# {"責務": {"EngineTests": "探索・モード・自己対局・昇格・計測の検査"}, "フィールド": []}
class EngineTests(unittest.TestCase):
    # {"責務": {"test_search": "勝ちの手の選択・同点・取消・終局・再現を検査する"}, "処理": ["ToyCore で探索する"], "引数": {}, "戻り値": []}
    def test_search(self) -> None:
        core, search = ToyCore(win_move="2h2i"), PuctSearch()
        for start in ((), ("7g7f",)):  # 先手番と後手番
            result = search.search(core, start, Uniform(), SearchBudget(60))
            self.assertEqual(result.move, "2h2i")
            self.assertGreater(result.value, 0)
            self.assertEqual(sum(result.visits.values()), 60)
        tie = search.search(ToyCore(), (), Uniform(), SearchBudget(0))
        self.assertEqual((tie.move, tie.visits), ("7g7f", {}))
        stopped = search.search(core, (), Uniform(), SearchBudget(60, cancelled=lambda: True))
        self.assertEqual(stopped.stop_reason, "cancelled")
        self.assertEqual(search.search(core, (), Uniform(), SearchBudget(60, seconds=0)).stop_reason, "time_limit")
        with self.assertRaises(ValueError):
            search.search(core, ("2h2i",), Uniform(), SearchBudget(1))

    # {"責務": {"test_modes": "Integrated と Full の回数・定跡・時間配分を検査する"}, "処理": ["モデル評価器と定跡の代役を使う"], "引数": {}, "戻り値": []}
    def test_modes(self) -> None:
        torch.manual_seed(1)
        evaluator = CrystalEvaluator(cm.build_model(8, 1))
        core = ToyCore()
        result = modes.play_integrated(core, (), evaluator, modes.IntegratedConfig(simulations=5))
        self.assertEqual((result.trace["mode"], result.trace["simulations"]), ("integrated", 5))

        # {"責務": {"Book": "常に 2g2f を返す定跡の代役"}, "フィールド": []}
        class Book:
            # {"責務": {"lookup": "固定の定跡手を返す"}, "処理": ["固定の値を返す"], "引数": {"sfen": "入力"}, "戻り値": {"result": "上の責務の値"}}
            def lookup(self, sfen):
                return "2g2f"

        config = modes.FullConfig(simulations=3, use_opening_book=True)
        self.assertEqual(modes.play_full(core, (), evaluator, config=config, book=Book()).stop_reason, "opening_book")
        full = modes.play_full(core, (), evaluator, {"remaining": 300.0}, modes.FullConfig(simulations=3))
        self.assertEqual(full.trace["mode"], "full")
        self.assertEqual(modes.SimpleTimeManager().allocate({"remaining": 300.0, "byoyomi": 5.0}), 15.0)

    # {"責務": {"test_selfplay_and_reanalysis": "相手の選択・記録の結果の向き・再評価を検査する"}, "処理": ["自己対局の記録を学習の検査に通し、再評価する"], "引数": {}, "戻り値": []}
    def test_selfplay_and_reanalysis(self) -> None:
        rng = np.random.default_rng(0)
        pool = {"historical": [("old", Uniform())], "current": []}
        self.assertEqual(selfplay.choose_opponent(pool, rng)[:2], ("historical", "old"))
        with self.assertRaises(ValueError):
            selfplay.choose_opponent({}, rng)
        core = ToyCore(win_move="2h2i", limit=40)
        records = selfplay.play_game(core, (), (Uniform(), Uniform()), simulations=40, seed=3)
        self.assertEqual(records[-1]["result"], "win")
        for record in records:
            ct.validate_sample(record)
            expected = "win" if record["ply"] % 2 == records[-1]["ply"] % 2 else "loss"
            self.assertEqual(record["result"], expected)
        self.assertEqual(records, selfplay.play_game(core, (), (Uniform(), Uniform()), simulations=40, seed=3))
        old = dict(records[0], policy={"7g7f": 1.0})
        new = reanalysis.reanalyze(core, lambda r: (), [old], Uniform(), "hash", 40)
        self.assertEqual(new[0]["target"], "reanalysis")
        self.assertEqual(max(new[0]["policy"], key=new[0]["policy"].get), "2h2i")
        self.assertEqual(old["policy"], {"7g7f": 1.0})

    # {"責務": {"test_promotion_and_reference": "スイート・昇格・役割の更新・Pure の着手を検査する"}, "処理": ["固定の勝敗で判定する"], "引数": {}, "戻り値": []}
    def test_promotion_and_reference(self) -> None:
        suite = [{"sfen": START, "legal": MOVES, "best": ["7g7f"], "outcome": 1}]
        report = promotion.evaluate_suite(Uniform(), suite)
        self.assertEqual((report["top1"], report["topk"], report["value_mse"]), (1.0, 1.0, 1.0))
        ok = promotion.judge_promotion(Runner((6, 0, 4)), "c", ["champion"], 10, 1, report, report)
        self.assertTrue(ok["promote"])
        worse = dict(report, top1=0.0)
        ng = promotion.judge_promotion(Runner((4, 0, 6)), "c", ["champion"], 10, 1, worse, report)
        self.assertEqual(ng["reasons"], ["score_below_min:champion", "suite_regression:top1"])
        with self.assertRaises(ValueError):
            promotion.judge_promotion(Runner((1, 0, 0)), "c", ["champion"], 1, 1, report, report)
        roles = promotion.update_roles({}, "a", {"validation_loss": 2.0, "raw_rating": 100})
        roles = promotion.update_roles(roles, "b", {"validation_loss": 1.0, "raw_rating": 90})
        self.assertEqual((roles["latest"]["sha256"], roles["best_validation"]["sha256"]), ("b", "b"))
        self.assertEqual(roles["best_raw_rating"]["sha256"], "a")
        self.assertNotIn("best_full_rating", roles)
        self.assertIn("pure_resnet_guided_search_v1", reference.PURE_REFERENCES)
        self.assertIn("crystal_l_v1", reference.PURE_REFERENCES)
        self.assertEqual(reference.one_ply_move(ToyCore("2h2i"), (), Uniform(), use_policy=True), "2h2i")

    # {"責務": {"test_benchmark_and_dashboard": "計測の値と表示データを検査する"}, "処理": ["小さな構成を測り、学習した manifest を表示する"], "引数": {}, "戻り値": []}
    def test_benchmark_and_dashboard(self) -> None:
        row = benchmark.measure_model(8, 1, repeats=1)
        self.assertGreater(row["latency_ms"], 0)
        self.assertIsNone(row["vram_bytes"])
        sample = {"sfen": START, "legal": MOVES, "policy": {"7g7f": 1.0}, "result": "win", "provenance": "self_play"}
        config = ct.TrainConfig(model_id="test_tiny_v0", width=8, depth=1, seed=1, batch_size=1)
        with tempfile.TemporaryDirectory(dir=REPO) as tmp:
            manifest = ct.run_training(config, [sample], Path(tmp))
        data = dashboard.build_dashboard(manifest, row, {"raw": 1500.0})
        self.assertEqual(data["ratings"], {"raw": 1500.0, "integrated": None, "full": None})
        self.assertIn("未計測", dashboard.render_html(data))


if __name__ == "__main__":
    unittest.main()
