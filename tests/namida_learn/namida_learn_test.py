"""tools/namida_learn の unittest（Deep CFR・完全情報の反実仮想学習・game tree の最良応答）。

前提: PyTorch（CPU 版でよい）と tools/learning_core。learning_core が別ブランチにある間は、
環境変数 KADOKA_LEARNING_CORE_DIR に「learning_core を含む dir」を指定する。
C++ の照合（game_tool）は環境変数 KADOKA_GAME_TOOL に namida_golem_game_tool のパスがある時だけ行う。
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

try:
    import torch
except ImportError:  # torch が無い環境では torch を使う検査だけを飛ばす（導入は learning_core の install_backend.sh）
    torch = None

from namida_learn import core, tictactoe  # noqa: E402
from namida_learn.features import KeyFeaturizer  # noqa: E402
from namida_learn.game_tree import (  # noqa: E402
    best_response_value,
    evaluate_profile,
    exploitability,
    load_tree,
    uniform_profile,
    write_profile,
)

try:
    core.load_learning_core()
    HAS_CORE = torch is not None
except RuntimeError:
    HAS_CORE = False

NEEDS_CORE = unittest.skipUnless(HAS_CORE, "torch と learning_core（KADOKA_LEARNING_CORE_DIR）が必要です")
GAME_TOOL = os.environ.get("KADOKA_GAME_TOOL")

# 同時手番のマッチングペニー（P1 は P0 の手を見ない）。均衡は両者が一様で、ゲーム値は 0。
PENNIES = json.dumps(
    {
        "name": "pennies", "adapter_version": "t1", "fingerprint": "pennies|t1",
        "infosets": [
            {"key": "0:", "player": 0, "actions": ["h", "t"]},
            {"key": "1:", "player": 1, "actions": ["h", "t"]},
        ],
        "nodes": [
            {"k": "D", "p": 0, "i": 0, "c": [1, 2], "pr": [], "u": [0, 0]},
            {"k": "D", "p": 1, "i": 1, "c": [3, 4], "pr": [], "u": [0, 0]},
            {"k": "D", "p": 1, "i": 1, "c": [5, 6], "pr": [], "u": [0, 0]},
            {"k": "T", "p": -1, "i": -1, "c": [], "pr": [], "u": [1, -1]},
            {"k": "T", "p": -1, "i": -1, "c": [], "pr": [], "u": [-1, 1]},
            {"k": "T", "p": -1, "i": -1, "c": [], "pr": [], "u": [-1, 1]},
            {"k": "T", "p": -1, "i": -1, "c": [], "pr": [], "u": [1, -1]},
        ],
    }
)


# {"責務": {"game_tool_tree": "C++ の game_tool で Kuhn poker の game tree を作って読み込む"}, "処理": ["tool tree kuhn を実行する", "JSON を読む"], "引数": {}, "戻り値": {"tree": "GameTree"}}
def game_tool_tree(game: str = "kuhn"):
    out = subprocess.run([GAME_TOOL, "tree", game], capture_output=True, text=True, check=True)
    return load_tree(out.stdout)


class GameTreeTest(unittest.TestCase):
    # {"責務": {"test_pennies_best_response": "マッチングペニーの搾取可能性が理論値と一致することを確かめる"}, "処理": ["一様は 0、常に h は 1"], "引数": {}, "戻り値": []}
    def test_pennies_best_response(self) -> None:
        tree = load_tree(PENNIES)
        self.assertAlmostEqual(exploitability(tree, uniform_profile(tree)), 0.0, places=12)
        always_h = [[1.0, 0.0], [1.0, 0.0]]
        # P0 が常に h なら P1 の最良応答（t）は +1、P1 が常に h なら P0 の最良応答（h）は +1。値は 0 なので (1+1)/2
        self.assertAlmostEqual(exploitability(tree, always_h), 1.0, places=12)
        self.assertAlmostEqual(best_response_value(tree, always_h, 1), 1.0, places=12)
        self.assertAlmostEqual(float(evaluate_profile(tree, uniform_profile(tree))[0]), 0.0, places=12)

    # {"責務": {"test_features": "キーの特徴量が決定的で、未知の語彙は 0 になることを確かめる"}, "処理": ["同じキーは同じ", "違うキーは違う", "未知の値は 0 ベクトルの欄"], "引数": {}, "戻り値": []}
    def test_features(self) -> None:
        f = KeyFeaturizer(["0:1:pb", "1:2:b", "0:0:"])
        a, b = f.encode("0:1:pb"), f.encode("0:1:pb")
        self.assertTrue(np.array_equal(a, b))
        self.assertFalse(np.array_equal(f.encode("0:1:pb"), f.encode("1:2:b")))
        self.assertEqual(float(f.encode("9:9:zz").sum()), 0.0)
        self.assertEqual(f.encode_all(["0:1:pb", "0:0:"]).shape, (2, f.dim))
        with self.assertRaises(ValueError):
            KeyFeaturizer(["0:1", "0:1:2"])

    @unittest.skipUnless(GAME_TOOL, "KADOKA_GAME_TOOL が未指定")
    # {"責務": {"test_matches_cpp": "Python の最良応答が C++ の game_tool eval と一致することを確かめる"}, "処理": ["一様と偏った戦略を C++ と Python で測る"], "引数": {}, "戻り値": []}
    def test_matches_cpp(self) -> None:
        tree = game_tool_tree("kuhn")
        rng = np.random.default_rng(3)
        profile = [(lambda v: (v / v.sum()).tolist())(rng.random(len(a)) + 0.1) for a in tree.info_actions]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "p.tsv"
            write_profile(tree, profile, path)
            out = subprocess.run([GAME_TOOL, "eval", "kuhn", str(path)], capture_output=True, text=True, check=True)
        self.assertAlmostEqual(json.loads(out.stdout)["exploitability"], exploitability(tree, profile), places=9)
        self.assertAlmostEqual(exploitability(tree, uniform_profile(tree)), 0.4583333333333333, places=9)


@NEEDS_CORE
class DeepCfrTest(unittest.TestCase):
    # {"責務": {"_config": "テスト用の小さな設定を返す"}, "処理": ["小さなネットと短い学習"], "引数": {"kwargs": "上書き"}, "戻り値": {"config": "DeepCfrConfig"}}
    @staticmethod
    def _config(**kwargs):
        from namida_learn.deep_cfr import DeepCfrConfig

        base = dict(iterations=6, traversals=60, regret_steps=40, strategy_steps=200, batch=128, width=16, depth=1, seed=1)
        base.update(kwargs)
        return DeepCfrConfig(**base)

    # {"責務": {"test_pennies_converges": "最小のゲームで搾取可能性が下がることを確かめる"}, "処理": ["学習して平均戦略の搾取可能性を測る"], "引数": {}, "戻り値": []}
    def test_pennies_converges(self) -> None:
        from namida_learn.deep_cfr import DeepCfr

        tree = load_tree(PENNIES)
        learner = DeepCfr(tree, self._config(iterations=10, traversals=100))
        history = learner.train(10, 10)
        self.assertLess(history[-1]["exploitability_average"], 0.2)
        self.assertEqual(learner.device.name, "cpu" if not torch.cuda.is_available() else learner.device.name)

    # {"責務": {"test_resume_matches": "途中で保存して再開した結果が、止めない実行と一致することを確かめる"}, "処理": ["4反復を一括と、2反復+保存+読込+2反復で比べる"], "引数": {}, "戻り値": []}
    def test_resume_matches(self) -> None:
        from namida_learn.deep_cfr import DeepCfr
        from namida_learn.core import load_learning_core

        device_mod, _b, _m = load_learning_core()
        device = device_mod.resolve_device("cpu")
        tree = load_tree(PENNIES)
        full = DeepCfr(tree, self._config(), device)
        full.train(4, 4)
        part = DeepCfr(tree, self._config(), device)
        part.train(2, 2)
        with tempfile.TemporaryDirectory() as tmp:
            part.save(Path(tmp))
            self.assertTrue((Path(tmp) / "regret_net_p0.pt").exists() and (Path(tmp) / "strategy_net.pt").exists())
            resumed = DeepCfr(tree, self._config(), device)
            resumed.load(Path(tmp))
            self.assertEqual(resumed.iteration, 2)
            resumed.train(4, 4)
        self.assertEqual(full.state_digest(), resumed.state_digest())

    # {"責務": {"test_checkpoint_rejects": "game の指紋・設定が違う checkpoint を拒否することを確かめる"}, "処理": ["指紋を変えた tree と設定を変えた学習器で読み込む"], "引数": {}, "戻り値": []}
    def test_checkpoint_rejects(self) -> None:
        from namida_learn.deep_cfr import DeepCfr

        tree = load_tree(PENNIES)
        learner = DeepCfr(tree, self._config())
        learner.train(1, 1)
        with tempfile.TemporaryDirectory() as tmp:
            learner.save(Path(tmp))
            other_tree = load_tree(PENNIES.replace("pennies|t1", "pennies|t2"))
            with self.assertRaises(ValueError):
                DeepCfr(other_tree, self._config()).load(Path(tmp))
            with self.assertRaises(ValueError):
                DeepCfr(tree, self._config(seed=99)).load(Path(tmp))

    # {"責務": {"test_gpu_request_falls_back": "GPU を要求しても、使えない環境では CPU へ落ちて学習が完了することを確かめる"}, "処理": ["gpu を要求して学習する", "CUDA があれば GPU で動くこと、無ければ理由が残ることを見る"], "引数": {}, "戻り値": []}
    def test_gpu_request_falls_back(self) -> None:
        from namida_learn.deep_cfr import DeepCfr
        from namida_learn.core import load_learning_core

        device_mod, _b, _m = load_learning_core()
        device = device_mod.resolve_device("gpu")
        learner = DeepCfr(load_tree(PENNIES), self._config(iterations=2), device)
        history = learner.train(2, 2)
        self.assertTrue(np.isfinite(history[-1]["exploitability_average"]))
        if torch.cuda.is_available():
            self.assertEqual(device.name, "gpu")
            self.assertEqual(next(learner.strategy_net.parameters()).device.type, "cuda")
        else:
            self.assertEqual(device.name, "cpu")
            self.assertTrue(device.fallback_reason)

    @unittest.skipUnless(GAME_TOOL, "KADOKA_GAME_TOOL が未指定")
    # {"責務": {"test_kuhn_improves": "Kuhn poker で学習後の搾取可能性が一様より大きく下がることを確かめる"}, "処理": ["10反復して一様の 0.458 と比べる"], "引数": {}, "戻り値": []}
    def test_kuhn_improves(self) -> None:
        from namida_learn.deep_cfr import DeepCfr

        tree = game_tool_tree("kuhn")
        learner = DeepCfr(tree, self._config(iterations=10, traversals=150, regret_steps=80, strategy_steps=600, width=32, depth=2))
        history = learner.train(10, 10)
        self.assertLess(history[-1]["exploitability_average"], 0.25)

    # {"責務": {"test_table_baseline": "表の比較実装が、ネットを使わずに学習できることを確かめる"}, "処理": ["table_baseline で学習する"], "引数": {}, "戻り値": []}
    def test_table_baseline(self) -> None:
        from namida_learn.deep_cfr import DeepCfr

        learner = DeepCfr(load_tree(PENNIES), self._config(iterations=8, traversals=100, table_baseline=True))
        history = learner.train(8, 8)
        self.assertLess(history[-1]["exploitability_average"], 0.2)
        self.assertIsNone(learner.strategy_net)


class RegretTargetTest(unittest.TestCase):
    # {"責務": {"_dataset": "小さなデータセットを作る"}, "処理": ["3行 × 3手の評価値"], "引数": {}, "戻り値": {"ds": "CounterfactualDataset"}}
    @staticmethod
    def _dataset():
        from namida_learn.counterfactual import CounterfactualDataset

        nan = np.nan
        q = np.array([[0.5, 1.0, nan], [0.2, nan, nan], [nan, 0.3, 0.0]], dtype=np.float32)
        legal = np.ones((3, 3), dtype=bool)
        conf = np.where(np.isnan(q), 0.0, 1.0).astype(np.float32)
        return CounterfactualDataset(
            game="g", model_version="v", x=np.zeros((3, 4), dtype=np.float32), legal=legal,
            actual=np.array([0, 0, 2]), q=q, confidence=conf, source=np.where(np.isnan(q), -1, 0).astype(np.int16),
            sources=["s"], depth=np.full((3, 3), -1, dtype=np.int16), outcome=np.array([1.0, -1.0, 0.0], dtype=np.float32),
            actual_value=np.full(3, nan, dtype=np.float32),
        )

    # {"責務": {"test_regret_semantics": "後悔 = max(0, Q_alt - Q_chosen)。未評価は NaN、実際の手の後悔は 0 であることを確かめる"}, "処理": ["各行の値を確かめる"], "引数": {}, "戻り値": []}
    def test_regret_semantics(self) -> None:
        from namida_learn.counterfactual import instantaneous_regret

        r = instantaneous_regret(self._dataset())
        self.assertEqual(float(r[0, 0]), 0.0)
        self.assertAlmostEqual(float(r[0, 1]), 0.5)
        self.assertTrue(np.isnan(r[0, 2]))
        self.assertTrue(np.isnan(r[1, 1]))
        # 行 2: 実際の手 2 の値 0.0 に対し、手 1 の値 0.3 は後悔 0.3。手 0 は未評価
        self.assertAlmostEqual(float(r[2, 1]), 0.3)
        self.assertTrue(np.isnan(r[2, 0]))

    # {"責務": {"test_missing_base_is_nan": "実際の手の値も actual_value も無い行を 0 にしないことを確かめる"}, "処理": ["基準を消して後悔を求める"], "引数": {}, "戻り値": []}
    def test_missing_base_is_nan(self) -> None:
        from namida_learn.counterfactual import instantaneous_regret

        ds = self._dataset()
        ds.q[0, 0] = np.nan
        ds.confidence[0, 0] = 0.0
        ds.source[0, 0] = -1
        self.assertTrue(np.isnan(instantaneous_regret(ds)[0]).all())
        ds.actual_value[0] = 0.0
        self.assertAlmostEqual(float(instantaneous_regret(ds)[0, 1]), 1.0)

    # {"責務": {"test_policy_target": "後悔マッチングの目標が後悔に比例し、全て 0 なら実際の手になることを確かめる"}, "処理": ["行0は手1だけ後悔があるので手1、行1は実際の手"], "引数": {}, "戻り値": []}
    def test_policy_target(self) -> None:
        from namida_learn.counterfactual import instantaneous_regret, regret_policy_target

        ds = self._dataset()
        target, valid = regret_policy_target(ds, instantaneous_regret(ds))
        self.assertTrue(valid.all())
        self.assertAlmostEqual(float(target[0, 1]), 1.0)
        self.assertAlmostEqual(float(target[1, 0]), 1.0)
        self.assertAlmostEqual(float(target[2, 1]), 1.0)

    # {"責務": {"test_save_load_roundtrip": "npz への保存と読み込みで全項目（NaN を含む）が一致することを確かめる"}, "処理": ["保存して読み戻し、配列を比べる", "版の違うファイルを拒否する"], "引数": {}, "戻り値": []}
    def test_save_load_roundtrip(self) -> None:
        from namida_learn.counterfactual import CounterfactualDataset

        ds = self._dataset()
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ds.npz"
            ds.save(path)
            back = CounterfactualDataset.load(path)
            self.assertEqual((back.game, back.model_version, back.sources), (ds.game, ds.model_version, ds.sources))
            for name in ("x", "legal", "actual", "q", "confidence", "source", "depth", "outcome", "actual_value"):
                self.assertTrue(np.array_equal(getattr(ds, name), getattr(back, name), equal_nan=True), name)
            np.savez(Path(tmp) / "bad.npz", meta=np.array(json.dumps({"format": "other"})))
            with self.assertRaises(ValueError):
                CounterfactualDataset.load(Path(tmp) / "bad.npz")

    # {"責務": {"test_validate_rejects": "合法でない手の評価・範囲外の信頼度を拒否することを確かめる"}, "処理": ["壊して validate する"], "引数": {}, "戻り値": []}
    def test_validate_rejects(self) -> None:
        ds = self._dataset()
        ds.validate()
        ds.legal[0, 1] = False
        with self.assertRaises(ValueError):
            ds.validate()
        ds = self._dataset()
        ds.confidence[0, 0] = 1.5
        with self.assertRaises(ValueError):
            ds.validate()


class TicTacToeTest(unittest.TestCase):
    # {"責務": {"test_minimax": "三目並べの厳密な値が正しいことを確かめる"}, "処理": ["初期局面は引き分け、勝ちの局面は 1"], "引数": {}, "戻り値": []}
    def test_minimax(self) -> None:
        empty = (0,) * 9
        self.assertEqual(tictactoe.value(empty), 0)
        # X が 0,1 を持ち、O が 3,4。X の手番で 2 に打てば勝ち
        board = (1, 1, 0, 2, 2, 0, 0, 0, 0)
        self.assertEqual(tictactoe.value(board), 1)
        self.assertEqual(tictactoe.q_values(board)[2], 1)
        self.assertEqual(len(tictactoe.all_positions()), 4520)

    # {"責務": {"test_dataset": "生成したデータが検査を通り、未評価を NaN で持つことを確かめる"}, "処理": ["生成して validate する"], "引数": {}, "戻り値": []}
    def test_dataset(self) -> None:
        ds = tictactoe.generate_dataset(30, 0.5, 0.5, 0.5, 0.3, seed=1)
        ds.validate()
        self.assertTrue(np.isnan(ds.q).any())
        self.assertTrue((ds.actual >= 0).all())


@NEEDS_CORE
class CounterfactualLearningTest(unittest.TestCase):
    # {"責務": {"test_counterfactual_beats_imitation": "同じ標本・同じ計算量で、反実仮想の学習が観測した手の模倣より最善手の一致率を上げることを確かめる"}, "処理": ["弱い行動方策の標本を作る", "imitation と regret_policy を同じ設定で学習する", "全局面の最善手一致率を比べる"], "引数": {}, "戻り値": []}
    def test_counterfactual_beats_imitation(self) -> None:
        from namida_learn.counterfactual import CounterfactualLearner, LearnerConfig
        from namida_learn.core import load_learning_core

        device_mod, _b, _m = load_learning_core()
        device = device_mod.resolve_device("cpu")
        ds = tictactoe.generate_dataset(400, 0.6, 0.6, 0.3, 0.3, seed=7)
        accuracy = {}
        for mode in ("imitation", "regret_policy"):
            learner = CounterfactualLearner(LearnerConfig(mode=mode, steps=600, batch=128, width=16, depth=1, seed=3), device)
            learner.fit(ds)
            accuracy[mode] = tictactoe.optimal_accuracy(learner.policy)
        self.assertGreater(accuracy["regret_policy"], accuracy["imitation"] + 0.05)

    # {"責務": {"test_unknown_mode_and_untrained": "未知のモードと未学習の利用を拒否することを確かめる"}, "処理": ["例外を確かめる"], "引数": {}, "戻り値": []}
    def test_unknown_mode_and_untrained(self) -> None:
        from namida_learn.counterfactual import CounterfactualLearner, LearnerConfig

        with self.assertRaises(ValueError):
            CounterfactualLearner(LearnerConfig(mode="nope"))
        learner = CounterfactualLearner(LearnerConfig())
        with self.assertRaises(RuntimeError):
            learner.policy(np.zeros((1, 27), dtype=np.float32), np.ones((1, 9), dtype=bool))


    @unittest.skipUnless(GAME_TOOL, "KADOKA_GAME_TOOL が未指定")
    # {"責務": {"test_run_records_discount_selection": "学習の実行口が、自分のゲームで割引指数を選び、その記録を学習結果へ残すことを確かめる"}, "処理": ["run_deep_cfr を game_tool つきで実行する", "結果 JSON の discount_selection を調べる"], "引数": {}, "戻り値": []}
    def test_run_records_discount_selection(self) -> None:
        from namida_learn import run_deep_cfr

        with tempfile.TemporaryDirectory() as tmp:
            tree_path = Path(tmp) / "kuhn.json"
            tree_path.write_text(subprocess.run([GAME_TOOL, "tree", "kuhn"], capture_output=True, text=True, check=True).stdout, encoding="utf-8")
            out = Path(tmp) / "out" / "result.json"
            code = run_deep_cfr.main([
                "--tree", str(tree_path), "--out", str(out), "--iterations", "2", "--traversals", "20", "--evaluate-every", "2",
                "--regret-steps", "5", "--strategy-steps", "5", "--device", "cpu", "--game-tool", GAME_TOOL, "--game-name", "kuhn",
                "--select-budget", "2000",
            ])
            self.assertEqual(code, 0)
            result = json.loads(out.read_text(encoding="utf-8"))
            selection = result["discount_selection"]
            self.assertTrue(selection["game"].startswith("kuhn"))
            self.assertEqual(selection["budget"], 2000)
            self.assertGreaterEqual(len(selection["trials"]), 2)
            self.assertIn(selection["chosen"], [t["params"] for t in selection["trials"]])
            # 自動選択の alpha・gamma が標本の重み（t^alpha・t^gamma）として学習の設定に入ること（#309）
            self.assertEqual(result["config"]["alpha"], selection["chosen"]["alpha"])
            self.assertEqual(result["config"]["gamma"], selection["chosen"]["gamma"])


class DiscountSelectionTest(unittest.TestCase):
    @unittest.skipUnless(GAME_TOOL, "KADOKA_GAME_TOOL が未指定")
    # {"責務": {"test_select_discount_per_game": "実行口が使う自動選択が、ゲームごとに自己計測した記録を返すことを確かめる（torch 不要）"}, "処理": ["kuhn と goofspiel4 で select_discount を呼ぶ"], "引数": {}, "戻り値": []}
    def test_select_discount_per_game(self) -> None:
        from namida_learn.run_deep_cfr import select_discount

        kuhn = select_discount(GAME_TOOL, "kuhn", 2000)
        goof = select_discount(GAME_TOOL, "goofspiel4", 2000)
        self.assertNotEqual(kuhn["game"], goof["game"])
        for selection in (kuhn, goof):
            self.assertGreaterEqual(len(selection["trials"]), 2)
            self.assertIn(selection["chosen"], [t["params"] for t in selection["trials"]])
        self.assertNotEqual(kuhn["trials"], goof["trials"])

    # {"責務": {"test_weight_powers": "自動選択の割引指数が標本の重みの指数に写り、線形指定と選択なしは 1 になることを確かめる（torch 不要）"}, "処理": ["選択あり・線形・選択なし・不正な値の4通りを確かめる"], "引数": {}, "戻り値": {}}
    def test_weight_powers(self) -> None:
        from namida_learn.run_deep_cfr import weight_powers

        selection = {"chosen": {"alpha": 1.5, "beta": 0.0, "gamma": 2.0}}
        self.assertEqual(weight_powers(selection, "selected"), (1.5, 2.0))
        self.assertEqual(weight_powers(selection, "linear"), (1.0, 1.0))
        self.assertEqual(weight_powers(None, "selected"), (1.0, 1.0))
        with self.assertRaises(ValueError):
            weight_powers({"chosen": {"alpha": -1.0, "beta": 0.0, "gamma": 2.0}}, "selected")
        with self.assertRaises(ValueError):
            weight_powers(selection, "unknown")


if __name__ == "__main__":
    unittest.main()
