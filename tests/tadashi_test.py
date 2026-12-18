"""タダシサノウタ（Issue #318）の検査。標準ライブラリの unittest と Torch（learning_core 経由）を使う。

引数1: kadoka_tadashi_judge の実行ファイルのパス
"""

from __future__ import annotations

import inspect
import json
import random
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))

from tools.learning_core.device import resolve_device  # noqa: E402

from tools.tadashi import env as tenv  # noqa: E402
from tools.tadashi import evaluate as tevaluate  # noqa: E402
from tools.tadashi import match as tmatch  # noqa: E402
from tools.tadashi import model as tmodel  # noqa: E402
from tools.tadashi import observation as tobs  # noqa: E402
from tools.tadashi import suites as tsuites  # noqa: E402
from tools.tadashi import trainer as ttrain  # noqa: E402
from tools.tadashi import vocab as tvocab  # noqa: E402

STARTPOS = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
JUDGE_PATH = sys.argv[1] if len(sys.argv) > 1 else ""
MANIFESTS = [
    REPO / "tools" / "tadashi" / "tadashi_sanouta_v1.manifest.json",
    REPO / "tools" / "tadashi" / "pure_legality_learning_v1.manifest.json",
]


# {
#   "責務": {"TadashiVocabTest": "行動語彙の番号と USI の往復変換を確かめる"},
#   "処理": ["行動語彙の大きさを確かめる", "代表的な指し手の往復を確かめる", "範囲外の番号を拒否する"]
# }
class TadashiVocabTest(unittest.TestCase):
    # {
    #   "責務": {"test_size_and_roundtrip": "行動数と往復変換の一致を確かめる"},
    #   "処理": ["行動数を確かめる", "端と代表の番号を往復させる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_size_and_roundtrip(self) -> None:
        self.assertEqual(tvocab.ACTION_COUNT, 13689)
        for action in (0, 1, 5000, 13121, 13122, 13688):
            self.assertEqual(tvocab.usi_to_index(tvocab.index_to_usi(action)), action)
        self.assertEqual(tvocab.index_to_usi(tvocab.usi_to_index("7g7f")), "7g7f")
        self.assertEqual(tvocab.index_to_usi(tvocab.usi_to_index("2b8h+")), "2b8h+")
        self.assertEqual(tvocab.index_to_usi(tvocab.usi_to_index("P*5e")), "P*5e")

    # {
    #   "責務": {"test_rejects_out_of_range": "範囲外の番号と不正な表記を拒否する"},
    #   "処理": ["範囲外の番号を試す", "不正な表記を試す"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_rejects_out_of_range(self) -> None:
        with self.assertRaises(ValueError):
            tvocab.index_to_usi(tvocab.ACTION_COUNT)
        with self.assertRaises(ValueError):
            tvocab.usi_to_index("7z7f")


# {
#   "責務": {"TadashiObservationTest": "観測がルールを含まず、駒の識別と持ち駒と手番だけを表すことを確かめる"},
#   "処理": ["次元数を確かめる", "平手の駒数を確かめる", "手番と持ち駒の値を確かめる", "観測の関数が局面文字列だけを引数に取ることを確かめる"]
# }
class TadashiObservationTest(unittest.TestCase):
    # {
    #   "責務": {"test_dimension_and_pieces": "次元数と平手の空升数（81 - 40）を確かめる"},
    #   "処理": ["ベクトルの長さを見る", "空升の識別の和を数える"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_dimension_and_pieces(self) -> None:
        vector = tobs.encode_observation(STARTPOS)
        self.assertEqual(len(vector), tobs.OBSERVATION_DIM)
        empty_count = sum(vector[square * tobs.TOKEN_COUNT] for square in range(81))
        self.assertEqual(empty_count, 81 - 40)

    # {
    #   "責務": {"test_side_and_hands": "手番と持ち駒の値を確かめる"},
    #   "処理": ["後手番の手番ビットを見る", "持ち駒の枚数の正規化を見る"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_side_and_hands(self) -> None:
        self.assertEqual(tobs.encode_observation("4k4/9/9/9/9/9/9/9/4K4 w - 1")[-1], 0.0)
        hands = tobs.encode_observation("4k4/9/9/9/9/9/9/9/4K4 b 2P 1")
        # 先手の歩は持ち駒の1番目の枠。枚数2 は one-hot の 2 番目に立つ
        base = 81 * tobs.TOKEN_COUNT
        self.assertEqual(hands[base + 2], 1.0)
        self.assertEqual(hands[base], 0.0)

    # {
    #   "責務": {"test_no_rule_argument": "観測関数がルールに関する引数を受け取らないことを確かめる"},
    #   "処理": ["encode_observation の引数名を調べる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_no_rule_argument(self) -> None:
        self.assertEqual(list(inspect.signature(tobs.encode_observation).parameters), ["sfen"])

    # {
    #   "責務": {"test_king_safety": "玉の観測値（emergent 指標、#318）が初期局面と単独の玉で正しく数えられることを確かめる"},
    #   "処理": ["平手の玉の味方の隣接数・覆われていない升数・前進段数を確かめる", "玉だけの局面で敵接触 0 と盤外を除く隣接数を確かめる", "玉の無い側を None にすることを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_king_safety(self) -> None:
        start = tobs.king_safety(STARTPOS)
        self.assertEqual(start["black"], {"shelter": 2, "exposure": 3, "enemy_contact": 0, "advance": 0})
        alone = tobs.king_safety("4k4/9/9/9/9/9/9/9/4K4 b - 1")
        self.assertEqual(alone["black"]["exposure"], 5)
        self.assertEqual(alone["white"]["exposure"], 5)
        self.assertIsNone(tobs.king_safety("4k4/9/9/9/9/9/9/9/9 b - 1")["black"])
        summary = tobs.summarize_king_safety([STARTPOS, "4k4/9/9/9/9/9/9/9/4K4 b - 1"])
        self.assertEqual(summary["black"]["count"], 2.0)
        self.assertAlmostEqual(summary["black"]["shelter"], 1.0)


# {
#   "責務": {"TadashiJudgeTest": "審判の応答と学習経路の分離を確かめる"},
#   "処理": ["合法・違法の判定を確かめる", "合法手一覧と局面進行を確かめる", "不正な入力で ERR を返すことを確かめる", "学習経路に合法手一覧が無いことを確かめる"]
# }
class TadashiJudgeTest(unittest.TestCase):
    # {
    #   "責務": {"setUpClass": "審判と評価の窓口を開く"},
    #   "処理": ["審判の実行ファイルを確かめる", "学習用と評価用の窓口を開く"],
    #   "引数": {"cls": "テストクラス"}, "戻り値": {}
    # }
    @classmethod
    def setUpClass(cls) -> None:
        if not JUDGE_PATH:
            raise RuntimeError("審判の実行ファイルのパスを引数で渡してください")
        cls.oracle = tenv.EvalOracle(JUDGE_PATH)
        cls.train_env = tenv.TrainingEnvironment(JUDGE_PATH)

    # {
    #   "責務": {"tearDownClass": "窓口を閉じる"},
    #   "処理": ["学習用と評価用の窓口を閉じる"],
    #   "引数": {"cls": "テストクラス"}, "戻り値": {}
    # }
    @classmethod
    def tearDownClass(cls) -> None:
        cls.train_env.close()
        cls.oracle.close()

    # {
    #   "責務": {"test_judge_bits": "合法手は 1、違法手は 0 を返すことを確かめる"},
    #   "処理": ["平手の合法手 7g7f を判定する", "違法な 7g7e と 5e5e を判定する"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_judge_bits(self) -> None:
        self.assertEqual(self.train_env.judge_batch(STARTPOS, ["7g7f", "7g7e", "5e5e"]), [1, 0, 0])

    # {
    #   "責務": {"test_legal_list_and_play": "合法手一覧が30手で、1手進めた局面が返ることを確かめる"},
    #   "処理": ["平手の合法手数を数える", "7g7f で局面を進める", "進めた局面で 7g7f が違法になることを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_legal_list_and_play(self) -> None:
        self.assertEqual(len(self.oracle.legal_moves(STARTPOS)), 30)
        after = self.oracle.play(STARTPOS, "7g7f")
        self.assertEqual(self.train_env.judge_batch(after, ["7g7f"]), [0])
        with self.assertRaises(RuntimeError):
            self.oracle.play(STARTPOS, "5e5e")

    # {
    #   "責務": {"test_error_responses": "不正な局面に ERR を返し、プロセスを保つことを確かめる"},
    #   "処理": ["不正な SFEN の LIST を送る", "直後に正常な判定が返ることを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_error_responses(self) -> None:
        process = tenv.JudgeProcess(JUDGE_PATH)
        try:
            self.assertEqual(process.request("LIST\tbad"), "ERR")
            self.assertEqual(process.request(f"JUDGE\t{STARTPOS}\t7g7f"), "1")
        finally:
            process.close()

    # {
    #   "責務": {"test_training_path_is_binary": "学習用の窓口が合法手一覧を返さないことを確かめる"},
    #   "処理": ["学習用の窓口の公開メソッドを調べる", "学習器のソースに合法手一覧の呼び出しが無いことを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_training_path_is_binary(self) -> None:
        public = {name for name in dir(tenv.TrainingEnvironment) if not name.startswith("_")}
        self.assertEqual(public, {"judge_batch", "close"})
        source = (REPO / "tools" / "tadashi" / "trainer.py").read_text(encoding="utf-8")
        self.assertNotIn("legal_moves", source)
        self.assertNotIn("EvalOracle", source)

    # {
    #   "責務": {"test_capture_detection": "取る手と取らない手を盤面から区別することを確かめる"},
    #   "処理": ["平手の 7g7f は取らない", "駒打ちは取らない"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_capture_detection(self) -> None:
        self.assertFalse(tenv._is_capture(STARTPOS, "7g7f"))
        self.assertFalse(tenv._is_capture(STARTPOS, "P*5e"))


# {
#   "責務": {"TadashiRewardTest": "報酬が審判の二値だけから作られ、禁止の報酬源を含まないことを確かめる"},
#   "処理": ["合法・違法の報酬値を確かめる", "報酬関数の引数を確かめる", "manifest の報酬と学習器の定数が一致することを確かめる", "損失の片側だけの場合を確かめる"]
# }
class TadashiRewardTest(unittest.TestCase):
    # {
    #   "責務": {"test_reward_values": "合法 +1、違法 -1、不正な値の拒否を確かめる"},
    #   "処理": ["ビット 1 と 0 の報酬を見る", "2 を拒否する"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_reward_values(self) -> None:
        self.assertEqual(ttrain.reward_from_bit(1), 1.0)
        self.assertEqual(ttrain.reward_from_bit(0), -1.0)
        with self.assertRaises(ValueError):
            ttrain.reward_from_bit(2)
        self.assertEqual(list(inspect.signature(ttrain.reward_from_bit).parameters), ["bit"])

    # {
    #   "責務": {"test_manifests_match": "各 manifest の報酬と禁止項目が学習器と一致することを確かめる"},
    #   "処理": ["manifest を読む", "報酬の値を学習器の定数と比べる", "禁止の報酬源が含まれることを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_manifests_match(self) -> None:
        for path in MANIFESTS:
            data = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual(data["reward"]["legal"], ttrain.REWARD_LEGAL)
            self.assertEqual(data["reward"]["illegal"], ttrain.REWARD_ILLEGAL)
            self.assertEqual(data["input"]["rule_features"], [])
            self.assertIn("勝敗", data["forbidden_reward_sources"])

    # {
    #   "責務": {"test_balanced_bce_one_class": "片側だけの候補でも損失が有限であることを確かめる"},
    #   "処理": ["全部合法の候補で損失を求める", "全部違法の候補で損失を求める"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_balanced_bce_one_class(self) -> None:
        import torch

        logits = torch.zeros(4)
        self.assertTrue(float(ttrain.balanced_bce(torch, logits, torch.ones(4))) > 0)
        self.assertTrue(float(ttrain.balanced_bce(torch, logits, torch.zeros(4))) > 0)


# {
#   "責務": {"TadashiTrainingTest": "学習・checkpoint・評価・検査・対局が小さな条件で動くことを確かめる"},
#   "処理": ["局面を集める", "各損失の種類で2回ずつ学習する", "checkpoint を保存して読み直す", "評価・反事実・未見局面・規則の網羅を確かめる", "raw と safe の対局と記録を確かめる"]
# }
class TadashiTrainingTest(unittest.TestCase):
    # {
    #   "責務": {"setUpClass": "局面を集め、審判の窓口と学習基盤の装置を用意する"},
    #   "処理": ["審判の実行ファイルを確かめる", "乱数の種 0 で平手からの局面を集める", "装置を CPU にする"],
    #   "引数": {"cls": "テストクラス"}, "戻り値": {}
    # }
    @classmethod
    def setUpClass(cls) -> None:
        if not JUDGE_PATH:
            raise RuntimeError("審判の実行ファイルのパスを引数で渡してください")
        cls.oracle = tenv.EvalOracle(JUDGE_PATH)
        cls.train_env = tenv.TrainingEnvironment(JUDGE_PATH)
        cls.positions = tenv.random_positions(cls.oracle, 4, 4, random.Random(0), 0.5)
        cls.device = resolve_device("cpu")

    # {
    #   "責務": {"tearDownClass": "窓口を閉じる"},
    #   "処理": ["学習用と評価用の窓口を閉じる"],
    #   "引数": {"cls": "テストクラス"}, "戻り値": {}
    # }
    @classmethod
    def tearDownClass(cls) -> None:
        cls.train_env.close()
        cls.oracle.close()

    # {
    #   "責務": {"test_random_positions_are_legal": "局面供給が合法手を持つ局面だけを返すことを確かめる"},
    #   "処理": ["供給した局面ごとに合法手一覧が空でないことを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_random_positions_are_legal(self) -> None:
        self.assertEqual(len(self.positions), 4)
        for sfen in self.positions:
            self.assertTrue(self.oracle.legal_moves(sfen))

    # {
    #   "責務": {"test_each_loss_trains": "pg・bce・pg+bce のそれぞれで学習が2回動き、学習曲線の長さが合うことを確かめる"},
    #   "処理": ["損失の種類ごとに小さな設定で学習する", "曲線の長さを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_each_loss_trains(self) -> None:
        for loss in ttrain.LOSS_KINDS:
            config = ttrain.TrainConfig(steps=2, positions_per_step=2, samples_per_position=4, seed=0, loss=loss, width=16, depth=1)
            model = tmodel.build_policy(0, self.device, config.width, config.depth)
            curve, _optimizer = ttrain.train(self.device, model, self.train_env, self.positions, config)
            self.assertEqual(len(curve), 2)

    # {
    #   "責務": {"test_checkpoint_roundtrip": "保存と再読込で重みが一致し、形式違いを拒否することを確かめる"},
    #   "処理": ["小さな設定で1回学習して保存する", "読み直して重みを比べる", "形式名を書き換えて拒否されることを確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_checkpoint_roundtrip(self) -> None:
        config = ttrain.TrainConfig(steps=1, positions_per_step=2, samples_per_position=4, seed=0, width=16, depth=1)
        model = tmodel.build_policy(0, self.device, config.width, config.depth)
        _curve, optimizer = ttrain.train(self.device, model, self.train_env, self.positions, config)
        with tempfile.TemporaryDirectory() as tmp:
            path = ttrain.save_checkpoint(Path(tmp) / "ckpt.pt", self.device, model, optimizer, config)
            reloaded, meta = ttrain.load_checkpoint(path, self.device, config)
            self.assertEqual(meta["config"]["seed"], 0)
            for left, right in zip(model.state_dict().values(), reloaded.state_dict().values()):
                self.assertTrue(self.device.torch.equal(left, right))
            payload = self.device.torch.load(path, weights_only=True)
            payload["meta"] = json.dumps({"format": "other", "config": {}})
            self.device.torch.save(payload, path)
            with self.assertRaises(ValueError):
                ttrain.load_checkpoint(path, self.device, config)

    # {
    #   "責務": {"test_evaluate_and_suites": "評価・反事実・未見局面・規則の網羅・対局の値の範囲を確かめる"},
    #   "処理": ["評価の率が 0〜1 か未定義かを確かめる", "反事実ペアを作って正答率を求める", "手続き生成の局面を作る", "規則の網羅を数える", "raw と safe の対局と記録の整合を確かめる"],
    #   "引数": {}, "戻り値": {}
    # }
    def test_evaluate_and_suites(self) -> None:
        import random as _random

        config = ttrain.TrainConfig(seed=0, width=16, depth=1)
        model = tmodel.build_policy(0, self.device, config.width, config.depth)
        metrics = tevaluate.evaluate(self.device, model, self.positions, self.oracle, samples=16, topk=32, seed=0)
        self.assertTrue(0.0 <= metrics["proposal_legal_rate"] <= 1.0)
        self.assertTrue(0.0 <= metrics["topk_recall"] <= 1.0)
        for value in metrics["by_category"].values():
            self.assertTrue(value["proposal_legal_rate"] is None or 0.0 <= value["proposal_legal_rate"] <= 1.0)

        rng = _random.Random(1)
        pairs = tsuites.counterfactual_pairs(self.oracle, self.positions, 4, rng)
        for pair in pairs:
            self.assertNotEqual(pair["base_label"], pair["edited_label"])
        flips = tsuites.flip_accuracy(self.device, model, pairs, 32)
        self.assertTrue(0.0 <= flips["flip_accuracy"] <= 1.0)

        synthetic = tsuites.synthetic_positions(self.oracle, 3, _random.Random(2), 2, 20)
        for sfen in synthetic:
            self.assertTrue(self.oracle.legal_moves(sfen))
        coverage = tsuites.rule_coverage(self.oracle, self.positions)
        self.assertEqual(set(coverage), {"move", "promotion", "drop"})

        for mode, attempts in (("raw", 1), ("safe", 3)):
            records: list = []
            game = tmatch.play_game(self.device, model, self.oracle, self.train_env, mode, attempts, 6, _random.Random(3), records, 0)
            self.assertIn(game["result"], {"model_illegal", "draw_cap", "model_wins_no_legal", "no_legal_moves_loss"})
            if mode == "raw":
                self.assertEqual(game["fallbacks"], 0)
            for record in records:
                self.assertIn(record["legal"], (0, 1))
            summary = tmatch.summarize_match([game], records)
            self.assertTrue(0.0 <= summary["raw_proposal_legal_rate"] <= 1.0)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
