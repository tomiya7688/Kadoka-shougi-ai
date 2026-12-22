"""泉のクリスタルスライム v0 の検査（標準ライブラリの unittest と PyTorch の CPU のみを使う）。

学習の試験は幅 8・深さ 1 の小さな CPU 設定だけを使う（重い学習は起動しない）。
"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
import torch

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

from crystal_slime import action as ca  # noqa: E402
from crystal_slime import checkpoint as cc  # noqa: E402
from crystal_slime import features as cf  # noqa: E402
from crystal_slime import model as cm  # noqa: E402
from crystal_slime import train as ct  # noqa: E402
from crystal_slime.raw_player import RawPlayer  # noqa: E402

START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
LEGAL_START = ["7g7f", "2g2f", "2h2i"]  # 試験用の合法手の一覧（符号化の検査に使う）
TINY = dict(width=8, depth=1)


def tiny_config(seed: int = 1, epochs: int = 3) -> ct.TrainConfig:
    # 学習率は試験が短く終わるよう大きめにする（この値は試験専用、#397）
    return ct.TrainConfig(model_id="test_tiny_v0", width=8, depth=1, seed=seed, epochs=epochs, batch_size=4, lr=1e-2)


def sample(policy_usi: str = "7g7f", result: str = "win", provenance: str = "self_play") -> dict:
    return {
        "sfen": START,
        "legal": LEGAL_START,
        "policy": {policy_usi: 1.0},
        "result": result,
        "provenance": provenance,
    }


class FeatureTests(unittest.TestCase):
    # {"責務": {"test_shape_and_pawns": "平手の形と歩の位置を検査する"}, "処理": ["形が (43,9,9)", "先手の歩は 7 段目の 9 枚"], "引数": {}, "戻り値": []}
    def test_shape_and_pawns(self) -> None:
        planes = cf.encode_sfen(START)
        self.assertEqual(planes.shape, (cf.IN_CHANNELS, 9, 9))
        self.assertEqual(planes[0, 6, :].sum(), 9)  # 先手の歩（チャンネル 0）が 7 段目に 9 枚
        self.assertEqual(planes[14 + 0, 2, :].sum(), 9)  # 後手の歩は 3 段目

    # {"責務": {"test_kings_and_side": "玉の位置と手番の面を検査する"}, "処理": ["先手玉は 9 段目の中央", "手番の面は先手番で 1"], "引数": {}, "戻り値": []}
    def test_kings_and_side(self) -> None:
        planes = cf.encode_sfen(START)
        self.assertEqual(planes[13, 8, 4], 1.0)  # 先手玉（チャンネル 13）
        self.assertEqual(planes[14 + 13, 0, 4], 1.0)  # 後手玉
        self.assertTrue(np.all(planes[42] == 1.0))
        white = cf.encode_sfen(START.replace(" b ", " w "))
        self.assertTrue(np.all(white[42] == 0.0))

    # {"責務": {"test_hand_and_promotion": "持ち駒の枚数と成り駒の位置を検査する"}, "処理": ["先手の持ち駒 2 枚は 2/18", "後手の持ち駒 3 枚は 3/18", "+P は成歩の面"], "引数": {}, "戻り値": []}
    def test_hand_and_promotion(self) -> None:
        planes = cf.encode_sfen("4k4/9/9/9/4+P4/9/9/9/4K4 b 2P1p 1")
        self.assertEqual(planes[7, 4, 4], 1.0)  # 先手の成歩（チャンネル 7）
        self.assertAlmostEqual(float(planes[28, 0, 0]), 2 / 18)  # 先手の持ち歩 2 枚
        self.assertAlmostEqual(float(planes[35, 0, 0]), 1 / 18)  # 後手の持ち歩 1 枚

    # {"責務": {"test_invalid_sfen": "不正な SFEN を ValueError にする"}, "処理": ["段の数が違う", "持ち駒に玉がある"], "引数": {}, "戻り値": []}
    def test_invalid_sfen(self) -> None:
        with self.assertRaises(ValueError):
            cf.encode_sfen("9/9 b - 1")
        with self.assertRaises(ValueError):
            cf.encode_sfen("4k4/9/9/9/9/9/9/9/4K4 b K 1")


class ActionTests(unittest.TestCase):
    # {"責務": {"test_known_indices": "既知の指し手の番号を検査する"}, "処理": ["7g7f は (56×81+47)×2", "P*5e は 13122+40"], "引数": {}, "戻り値": []}
    def test_known_indices(self) -> None:
        self.assertEqual(ca.POLICY_DIM, 13689)
        self.assertEqual(ca.action_index("7g7f"), 9166)
        self.assertEqual(ca.action_index("P*5e"), 13162)

    # {"責務": {"test_round_trip_all": "全番号で符号化と復号が往復することを検査する"}, "処理": ["各番号を USI にし、もう一度番号にする"], "引数": {}, "戻り値": []}
    def test_round_trip_all(self) -> None:
        for index in range(ca.POLICY_DIM):
            self.assertEqual(ca.action_index(ca.usi_from_index(index)), index)

    # {"責務": {"test_invalid_usi": "符号化できない指し手を ValueError にする"}, "処理": ["形の違う文字列を渡す"], "引数": {}, "戻り値": []}
    def test_invalid_usi(self) -> None:
        with self.assertRaises(ValueError):
            ca.action_index("xx")
        with self.assertRaises(ValueError):
            ca.usi_from_index(ca.POLICY_DIM)


class ModelTests(unittest.TestCase):
    # {"責務": {"test_sizes_grow": "Crystal-S/M/L のパラメータ数が S < M < L になることを検査する"}, "処理": ["3 階級のモデルを作って数える"], "引数": {}, "戻り値": []}
    def test_sizes_grow(self) -> None:
        counts = []
        for name in ("crystal_s_v1", "crystal_m_v1", "crystal_l_v1"):
            size = cm.CRYSTAL_SIZES[name]
            counts.append(cm.param_count(cm.build_model(size["width"], size["depth"])))
        self.assertLess(counts[0], counts[1])
        self.assertLess(counts[1], counts[2])

    # {"責務": {"test_forward_shapes": "出力の形を検査する"}, "処理": ["小さなモデルに 2 局面を入れる"], "引数": {}, "戻り値": []}
    def test_forward_shapes(self) -> None:
        net = cm.build_model(**TINY)
        x = torch.from_numpy(np.stack([cf.encode_sfen(START)] * 2))
        policy, wdl = net(x)
        self.assertEqual(tuple(policy.shape), (2, ca.POLICY_DIM))
        self.assertEqual(tuple(wdl.shape), (2, 3))


class TrainTests(unittest.TestCase):
    # {"責務": {"test_invalid_samples": "不正な学習データを ValueError にする"}, "処理": ["教師に合法手以外", "未知の出典", "合法手が空"], "引数": {}, "戻り値": []}
    def test_invalid_samples(self) -> None:
        bad_policy = sample("P*5e")  # 合法手に無い指し手
        with self.assertRaises(ValueError):
            ct.encode_samples([bad_policy])
        with self.assertRaises(ValueError):
            ct.encode_samples([sample(provenance="unknown")])
        empty_legal = sample()
        empty_legal["legal"] = []
        with self.assertRaises(ValueError):
            ct.encode_samples([empty_legal])

    # {"責務": {"test_mask_and_weight": "合法手マスク・教師の正規化・出典の重みを検査する"}, "処理": ["マスクの数は合法手の数", "外部棋譜の重みは 0.5"], "引数": {}, "戻り値": []}
    def test_mask_and_weight(self) -> None:
        x, legal, target, result, weight = ct.encode_samples([sample(), sample(provenance="external")])
        self.assertEqual(int(legal[0].sum()), len(LEGAL_START))
        self.assertAlmostEqual(float(target[0].sum()), 1.0, places=6)
        self.assertEqual(int(result[0]), ct.RESULT_INDEX["win"])
        self.assertEqual(float(weight[0]), 1.0)
        self.assertEqual(float(weight[1]), ct.PROVENANCE_WEIGHT["external"])

    # {"責務": {"test_loss_decreases": "少数の学習で損失が下がることを検査する"}, "処理": ["同じ局面 8 件を 3 エポック学習する", "最初と最後の損失を比べる"], "引数": {}, "戻り値": []}
    def test_loss_decreases(self) -> None:
        samples = [sample() for _ in range(8)]
        _, history = ct.train(tiny_config(), samples)
        self.assertEqual(len(history), 3)
        self.assertLess(history[-1]["loss"], history[0]["loss"])

    # {"責務": {"test_deterministic": "同じ種と同じ学習データで同じ重みになることを検査する"}, "処理": ["同じ設定で 2 回学習し、重みのハッシュを比べる"], "引数": {}, "戻り値": []}
    def test_deterministic(self) -> None:
        samples = [sample(), sample("2g2f", "loss")]
        a, _ = ct.train(tiny_config(seed=7, epochs=1), samples)
        b, _ = ct.train(tiny_config(seed=7, epochs=1), samples)
        self.assertEqual(cc.weights_digest(a), cc.weights_digest(b))

    # {"責務": {"test_empty_samples": "学習データが空なら ValueError にする"}, "処理": ["空の列で学習する"], "引数": {}, "戻り値": []}
    def test_empty_samples(self) -> None:
        with self.assertRaises(ValueError):
            ct.train(tiny_config(), [])


class CheckpointAndRawTests(unittest.TestCase):
    # {"責務": {"setUp": "小さな学習を 1 回行い、保存先を作る"}, "処理": ["学習して保存する"], "引数": {}, "戻り値": []}
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name) / "ckpt"
        self.manifest = ct.run_training(tiny_config(seed=3, epochs=1), [sample(), sample("2g2f", "draw")], self.root)

    # {"責務": {"tearDown": "保存先を消す"}, "処理": ["一時ディレクトリを閉じる"], "引数": {}, "戻り値": []}
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {"責務": {"test_manifest_lineage": "系譜に特徴量・行動符号化・構成・学習の記録が入ることを検査する"}, "処理": ["manifest の主要な欄を見る"], "引数": {}, "戻り値": []}
    def test_manifest_lineage(self) -> None:
        self.assertEqual(self.manifest["feature_schema"], cf.FEATURE_SCHEMA)
        self.assertEqual(self.manifest["action_schema"], ca.ACTION_SCHEMA)
        self.assertEqual(self.manifest["policy_dim"], ca.POLICY_DIM)
        self.assertEqual(len(self.manifest["training"]["dataset_sha256"]), 64)
        self.assertEqual(self.manifest["training"]["config"]["seed"], 3)

    # {"責務": {"test_load_rejects_schema_mismatch": "特徴量の版が違えば読み込みを拒否することを検査する"}, "処理": ["manifest の版を書き換えて読む"], "引数": {}, "戻り値": []}
    def test_load_rejects_schema_mismatch(self) -> None:
        path = self.root / cc.MANIFEST_NAME
        data = json.loads(path.read_text(encoding="utf-8"))
        data["feature_schema"] = "shogi_resnet_features_v0"
        path.write_text(json.dumps(data), encoding="utf-8")
        with self.assertRaises(ValueError):
            cc.load_checkpoint(self.root)

    # {"責務": {"test_load_rejects_weight_tamper": "重みが manifest と違えば読み込みを拒否することを検査する"}, "処理": ["別の乱数の重みで上書きして読む"], "引数": {}, "戻り値": []}
    def test_load_rejects_weight_tamper(self) -> None:
        torch.manual_seed(99)
        other = cm.build_model(**TINY)
        torch.save(other.state_dict(), self.root / cc.WEIGHTS_NAME)
        with self.assertRaises(ValueError):
            cc.load_checkpoint(self.root)

    # {"責務": {"test_raw_legal_only": "合法手以外が高得点でも選ばれないことを検査する"}, "処理": ["非合法手の方策バイアスを大きくして選ばせる"], "引数": {}, "戻り値": []}
    def test_raw_legal_only(self) -> None:
        player = RawPlayer(self.root)
        with torch.no_grad():
            player.model.policy[-1].bias[ca.action_index("P*5e")] = 1000.0
        result = player.choose(START, LEGAL_START)
        self.assertIn(result["move"], LEGAL_START)
        self.assertEqual(result["stop_reason"], "raw_policy_argmax")
        self.assertEqual(result["mode"], "raw")

    # {"責務": {"test_raw_tie_breaks_by_order": "同点なら渡した並び順の先頭を選ぶことを検査する"}, "処理": ["方策の出力を 0 にして並び順を入れ替える"], "引数": {}, "戻り値": []}
    def test_raw_tie_breaks_by_order(self) -> None:
        player = RawPlayer(self.root)
        with torch.no_grad():
            player.model.policy[-1].weight.zero_()
            player.model.policy[-1].bias.zero_()
        self.assertEqual(player.choose(START, LEGAL_START)["move"], LEGAL_START[0])
        reversed_order = list(reversed(LEGAL_START))
        self.assertEqual(player.choose(START, reversed_order)["move"], reversed_order[0])

    # {"責務": {"test_raw_rejects_empty_and_duplicate": "空の合法手と重複を ValueError にすることを検査する"}, "処理": ["空の一覧と重複のある一覧を渡す"], "引数": {}, "戻り値": []}
    def test_raw_rejects_empty_and_duplicate(self) -> None:
        player = RawPlayer(self.root)
        with self.assertRaises(ValueError):
            player.choose(START, [])
        with self.assertRaises(ValueError):
            player.choose(START, ["7g7f", "7g7f"])

    # {"責務": {"test_side_flip_changes_input": "先後の反転で入力の手番の面だけが変わることを検査する"}, "処理": ["同じ盤面を手番だけ変えて面を比べる"], "引数": {}, "戻り値": []}
    def test_side_flip_changes_input(self) -> None:
        black = cf.encode_sfen(START)
        white = cf.encode_sfen(START.replace(" b ", " w "))
        diff = np.argwhere(black != white)
        self.assertTrue(np.all(diff[:, 0] == 42))


if __name__ == "__main__":
    unittest.main()
