"""泉のクリスタルスライム v0 の検査（標準ライブラリの unittest と PyTorch の CPU のみを使う）。

学習の試験は幅 8・深さ 1 の小さな CPU 設定だけを使う（重い学習は起動しない）。
"""

from __future__ import annotations

import json
import math
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
import torch

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

from crystal_slime import action as ca  # noqa: E402
from crystal_slime import benchmark as cb  # noqa: E402
from crystal_slime import checkpoint as cc  # noqa: E402
from crystal_slime import features as cf  # noqa: E402
from crystal_slime import model as cm  # noqa: E402
from crystal_slime import mixture as cmx  # noqa: E402
from crystal_slime import train as ct  # noqa: E402
from crystal_slime import validation as cv  # noqa: E402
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


class MixtureTests(unittest.TestCase):
    # {"責務": {"pools": "試験用の母集団を種類ごとに作る"}, "処理": ["出典と結果と指し手を変えて一意な件を並べる"], "引数": {}, "戻り値": ["種類から件の列への辞書"]}
    def pools(self) -> dict:
        strong = [sample(p, r, "self_play") for p in ("7g7f", "2g2f", "2h2i") for r in ("win", "draw")][:5]
        state = [sample("7g7f", "loss", "external"), sample("2g2f", "loss", "self_play")]
        tactical = [sample("2h2i", "draw", "self_play"), sample("2g2f", "win", "external")]
        rare = [sample("2h2i", "loss", "external")]
        return {"strong_quality": strong, "state_coverage": state, "tactical_coverage": tactical, "rare_state": rare}

    # {"責務": {"test_counts_follow_ratio": "既定の混合比で件数が決まり、記録と照合できることを検査する"}, "処理": ["総件数 10 で混合する", "件数が 5・2・2・1 になり verify が通ることを見る"], "引数": {}, "戻り値": []}
    def test_counts_follow_ratio(self) -> None:
        samples, manifest = cmx.build_mixture(self.pools(), cmx.DEFAULT_RATIOS, 10, seed=7)
        self.assertEqual(len(samples), 10)
        counts = {k: v["count"] for k, v in manifest["kinds"].items()}
        self.assertEqual(counts, {"strong_quality": 5, "state_coverage": 2, "tactical_coverage": 2, "rare_state": 1})
        self.assertEqual(manifest["schema"], cmx.MIXTURE_SCHEMA)
        self.assertTrue(cmx.verify_mixture(manifest, samples))

    # {"責務": {"test_allocate_remainder": "最大剰余法で同点の時は種類の順に割り振ることを検査する"}, "処理": ["総件数 3 の割り振りを見る"], "引数": {}, "戻り値": []}
    def test_allocate_remainder(self) -> None:
        counts = cmx.allocate_counts(cmx.DEFAULT_RATIOS, 3)
        self.assertEqual(counts, {"strong_quality": 1, "state_coverage": 1, "tactical_coverage": 1, "rare_state": 0})
        self.assertEqual(sum(counts.values()), 3)

    # {"責務": {"test_same_seed_same_digest": "同じ種なら同じ混合になり、種が違えば並びが変わることを検査する"}, "処理": ["同じ種で 2 回混合して SHA-256 を比べる", "別の種で比べる"], "引数": {}, "戻り値": []}
    def test_same_seed_same_digest(self) -> None:
        _, a = cmx.build_mixture(self.pools(), cmx.DEFAULT_RATIOS, 10, seed=7)
        _, b = cmx.build_mixture(self.pools(), cmx.DEFAULT_RATIOS, 10, seed=7)
        _, c = cmx.build_mixture(self.pools(), cmx.DEFAULT_RATIOS, 10, seed=8)
        self.assertEqual(a["mixture_sha256"], b["mixture_sha256"])
        self.assertNotEqual(a["mixture_sha256"], c["mixture_sha256"])

    # {"責務": {"test_shortage_rejected": "母集団が足りない時は重複で埋めず拒否することを検査する"}, "処理": ["希少な局面の母集団を空にして混合する"], "引数": {}, "戻り値": []}
    def test_shortage_rejected(self) -> None:
        pools = self.pools()
        pools["rare_state"] = []
        with self.assertRaises(ValueError):
            cmx.build_mixture(pools, cmx.DEFAULT_RATIOS, 10, seed=7)

    # {"責務": {"test_bad_inputs_rejected": "混合比・種類・総件数の不正を拒否することを検査する"}, "処理": ["合計が 1 でない比、欠けた種類、未知の種類、0 件の総数を試す"], "引数": {}, "戻り値": []}
    def test_bad_inputs_rejected(self) -> None:
        bad_sum = dict(cmx.DEFAULT_RATIOS, strong_quality=0.4)
        missing = {k: v for k, v in cmx.DEFAULT_RATIOS.items() if k != "rare_state"}
        for call in (
            lambda: cmx.build_mixture(self.pools(), bad_sum, 10, seed=1),
            lambda: cmx.build_mixture(self.pools(), missing, 10, seed=1),
            lambda: cmx.build_mixture(dict(self.pools(), unknown=[]), cmx.DEFAULT_RATIOS, 10, seed=1),
            lambda: cmx.build_mixture(self.pools(), cmx.DEFAULT_RATIOS, 0, seed=1),
        ):
            with self.assertRaises(ValueError):
                call()

    # {"責務": {"test_verify_rejects_change": "学習データを書き換えたら照合が失敗することを検査する"}, "処理": ["1 件の結果を変えて verify する"], "引数": {}, "戻り値": []}
    def test_verify_rejects_change(self) -> None:
        samples, manifest = cmx.build_mixture(self.pools(), cmx.DEFAULT_RATIOS, 10, seed=7)
        changed = [dict(s) for s in samples]
        changed[0] = dict(changed[0], result="loss" if changed[0]["result"] != "loss" else "win")
        with self.assertRaises(ValueError):
            cmx.verify_mixture(manifest, changed)

    # {"責務": {"test_train_records_mixture": "学習の系譜に混合の記録が入り、照合が一致しない学習を拒否することを検査する"}, "処理": ["混合データで小さく学習して manifest を見る", "別のデータで学習して拒否されるか見る"], "引数": {}, "戻り値": []}
    def test_train_records_mixture(self) -> None:
        samples, manifest = cmx.build_mixture(self.pools(), cmx.DEFAULT_RATIOS, 10, seed=7)
        with tempfile.TemporaryDirectory() as tmp:
            out = ct.run_training(tiny_config(seed=2, epochs=1), samples, Path(tmp) / "ok", mixture=manifest)
            self.assertEqual(out["training"]["mixture"]["mixture_sha256"], manifest["mixture_sha256"])
            with self.assertRaises(ValueError):
                ct.run_training(tiny_config(seed=2, epochs=1), samples[:-1], Path(tmp) / "ng", mixture=manifest)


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


class ValidationTests(unittest.TestCase):
    # {"責務": {"setUp": "小さな学習を 1 回行い、保存先と検証データを作る"}, "処理": ["学習して保存する", "検証データを 2 件作る"], "引数": {}, "戻り値": []}
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name) / "ckpt"
        self.manifest = ct.run_training(tiny_config(seed=5, epochs=1), [sample(), sample("2g2f", "draw")], self.root)
        self.model, _ = cc.load_checkpoint(self.root)
        self.model.eval()
        self.valid = [sample("7g7f", "loss"), sample("2h2i", "win", "external")]

    # {"責務": {"tearDown": "保存先を消す"}, "処理": ["一時ディレクトリを閉じる"], "引数": {}, "戻り値": []}
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {"責務": {"test_target_tie_breaks_by_legal_order": "教師分布の同点は合法手の並び順の先頭になることを検査する"}, "処理": ["同点の教師分布を作り、最善手を見る"], "引数": {}, "戻り値": []}
    def test_target_tie_breaks_by_legal_order(self) -> None:
        s = dict(sample(), policy={"2g2f": 0.5, "7g7f": 0.5}, legal=["7g7f", "2g2f", "2h2i"])
        self.assertEqual(cv.target_usi(s), "7g7f")

    # {"責務": {"test_topk_covers_all_legal": "順位が合法手の数以上なら的中率が 1 になることを検査する"}, "処理": ["k を 3（合法手の数）にして測る"], "引数": {}, "戻り値": []}
    def test_topk_covers_all_legal(self) -> None:
        metrics = cv.policy_topk(self.model, self.valid, ks=(3,))
        self.assertEqual(metrics["top3"], 1.0)
        self.assertEqual(metrics["count"], 2)

    # {"責務": {"test_topk_monotonic": "順位を増やすと的中率が下がらないことを検査する"}, "処理": ["k=1,2,3 で測る"], "引数": {}, "戻り値": []}
    def test_topk_monotonic(self) -> None:
        metrics = cv.policy_topk(self.model, self.valid, ks=(1, 2, 3))
        self.assertLessEqual(metrics["top1"], metrics["top2"])
        self.assertLessEqual(metrics["top2"], metrics["top3"])

    # {"責務": {"test_rejects_bad_inputs": "空の検証データと不正な順位を拒否することを検査する"}, "処理": ["空・順位 0 を渡す"], "引数": {}, "戻り値": []}
    def test_rejects_bad_inputs(self) -> None:
        with self.assertRaises(ValueError):
            cv.policy_topk(self.model, [])
        with self.assertRaises(ValueError):
            cv.policy_topk(self.model, self.valid, ks=(0,))
        with self.assertRaises(ValueError):
            cv.value_calibration(self.model, [])
        with self.assertRaises(ValueError):
            cv.value_calibration(self.model, self.valid, bins=0)

    # {"責務": {"test_calibration_counts": "較正の区間の件数が検証データの件数と一致し、ECE が 0 から 1 の間に入ることを検査する"}, "処理": ["区間を 5 つにして測る"], "引数": {}, "戻り値": []}
    def test_calibration_counts(self) -> None:
        metrics = cv.value_calibration(self.model, self.valid, bins=5)
        self.assertEqual(len(metrics["bins"]), 5)
        self.assertEqual(sum(b["count"] for b in metrics["bins"]), 2)
        self.assertGreaterEqual(metrics["ece"], 0.0)
        self.assertLessEqual(metrics["ece"], 1.0)

    # {"責務": {"test_heldout_overlap_rejected": "学習データと同じ局面の検証を拒否することを検査する"}, "処理": ["同じ SFEN を学習と検証に入れる"], "引数": {}, "戻り値": []}
    def test_heldout_overlap_rejected(self) -> None:
        other = dict(sample(), sfen=START.replace(" b ", " w "))
        self.assertTrue(cv.check_heldout(self.valid, [other]))
        with self.assertRaises(ValueError):
            cv.check_heldout(self.valid, self.valid)

    # {"責務": {"test_record_lineage": "検証の記録が系譜と保存された重みの SHA-256 を持つことを検査する"}, "処理": ["run_validation を呼んで主要な欄を見る"], "引数": {}, "戻り値": []}
    def test_record_lineage(self) -> None:
        other = dict(sample(), sfen=START.replace(" b ", " w "))
        record = cv.run_validation(self.root, self.valid, train=[other], ks=(1, 3), bins=4)
        self.assertEqual(record["schema"], cv.VALIDATION_SCHEMA)
        self.assertEqual(record["model_id"], "test_tiny_v0")
        self.assertEqual(record["weights_sha256"], self.manifest["weights_sha256"])
        self.assertEqual(record["feature_schema"], cf.FEATURE_SCHEMA)
        self.assertEqual(len(record["validation_sha256"]), 64)
        self.assertIn("未判定", record["promotion"])

    # {"責務": {"test_main_writes_json": "コマンドラインの出力が JSON として読めることを検査する"}, "処理": ["--out に書いて読み直す"], "引数": {}, "戻り値": []}
    def test_main_writes_json(self) -> None:
        data = Path(self._tmp.name) / "valid.jsonl"
        data.write_text("\n".join(json.dumps(s) for s in self.valid) + "\n", encoding="utf-8")
        out = Path(self._tmp.name) / "record.json"
        code = cv.main(["--ckpt", str(self.root), "--data", str(data), "--out", str(out)])
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(out.read_text(encoding="utf-8"))["schema"], cv.VALIDATION_SCHEMA)


class BenchmarkTests(unittest.TestCase):
    # {"責務": {"test_macs_match_formula": "積和数のフックの数え方が層ごとの式と一致することを検査する"}, "処理": ["幅 8・深さ 1 のモデルの各層の式を足す", "フックの結果と比べる"], "引数": {}, "戻り値": []}
    def test_macs_match_formula(self) -> None:
        expected = (
            8 * 81 * 43 * 9  # 入力の畳み込み
            + 2 * 8 * 81 * 8 * 9  # 残差ブロックの 2 つの 3x3 畳み込み
            + 8 * 81 * 8  # 方策の 1x1 畳み込み
            + 8 * 81 * ca.POLICY_DIM  # 方策の全結合
            + 4 * 81 * 8  # 価値の 1x1 畳み込み
            + 4 * 81 * 64  # 価値の隠れ層
            + 64 * 3  # 価値の出力
        )
        self.assertEqual(cb.count_macs(cm.build_model(**TINY)), expected)

    # {"責務": {"test_macs_grow": "Crystal-S/M/L の積和数が S < M < L になることを検査する"}, "処理": ["3 階級の積和数を数える"], "引数": {}, "戻り値": []}
    def test_macs_grow(self) -> None:
        macs = []
        for name in ("crystal_s_v1", "crystal_m_v1", "crystal_l_v1"):
            size = cm.CRYSTAL_SIZES[name]
            macs.append(cb.count_macs(cm.build_model(size["width"], size["depth"])))
        self.assertLess(macs[0], macs[1])
        self.assertLess(macs[1], macs[2])

    # {"責務": {"test_record_fields": "計測記録の項目と値を検査する"}, "処理": ["Crystal-S を回数 1 で計測する", "パラメータ数と積和数が構成から得た値と一致するか確かめる"], "引数": {}, "戻り値": []}
    def test_record_fields(self) -> None:
        record = cb.benchmark_size("crystal_s_v1", warmup=0, iters=1)
        size = cm.CRYSTAL_SIZES["crystal_s_v1"]
        model = cm.build_model(size["width"], size["depth"])
        self.assertEqual(record["schema"], cb.BENCHMARK_SCHEMA)
        self.assertEqual((record["width"], record["depth"]), (size["width"], size["depth"]))
        self.assertEqual(record["params"], cm.param_count(model))
        self.assertEqual(record["macs_per_sample"], cb.count_macs(model))
        self.assertEqual(record["device"], "cpu")
        self.assertTrue(math.isfinite(record["latency"]["median_ms"]))
        self.assertGreater(record["latency"]["median_ms"], 0.0)
        self.assertEqual(record["latency"]["iters"], 1)

    # {"責務": {"test_rejects_bad_inputs": "不正な大きさ・回数を拒否することを検査する"}, "処理": ["未知の名前と範囲外の回数を渡す"], "引数": {}, "戻り値": []}
    def test_rejects_bad_inputs(self) -> None:
        with self.assertRaises(ValueError):
            cb.benchmark_size("crystal_xl_v1", warmup=0, iters=1)
        with self.assertRaises(ValueError):
            cb.benchmark_size("crystal_s_v1", warmup=-1, iters=1)
        with self.assertRaises(ValueError):
            cb.benchmark_size("crystal_s_v1", warmup=0, iters=0)
        with self.assertRaises(ValueError):
            cb.measure_latency(cm.build_model(**TINY), warmup=0, iters=True)

    # {"責務": {"test_main_writes_json": "計測の JSON をファイルへ書けることを検査する"}, "処理": ["Crystal-S を回数 1 で計測して一時ファイルへ書く", "schema と記録の数を確かめる"], "引数": {}, "戻り値": []}
    def test_main_writes_json(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "bench.json"
            status = cb.main(["--model-id", "crystal_s_v1", "--warmup", "0", "--iters", "1", "--out", str(out)])
            data = json.loads(out.read_text(encoding="utf-8"))
        self.assertEqual(status, 0)
        self.assertEqual(data["schema"], cb.BENCHMARK_SCHEMA)
        self.assertEqual([r["model_id"] for r in data["records"]], ["crystal_s_v1"])


if __name__ == "__main__":
    unittest.main()
