"""番犬ヌーヌーの NN 専門モデルの接続部品の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import hashlib
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import neural_specialist as ns  # noqa: E402


# {
#   "責務": {"NeuralSpecialistTest": "学習設定・実行先・合法手の選択・NN 専門モデルの学習と記録を確かめる"},
#   "処理": ["設定の範囲検査を確かめる", "実行先の決定を確かめる", "合法手の選択と fallback を確かめる", "学習の記録と sha256 を確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の名前を使わず、文字列の着手で検査する（ゲーム非依存の確認）"]
# }
class NeuralSpecialistTest(unittest.TestCase):
    # {
    #   "責務": {"_fake_trainer": "成果物として固定の文字列を書く学習器を作る"},
    #   "戻り値": {"trainer": "学習器"}
    # }
    @staticmethod
    def _fake_trainer(content: bytes):
        def trainer(samples, config, artifact_path, device):
            artifact_path.write_bytes(content)

        return trainer

    # {
    #   "責務": {"test_config_defaults_are_valid": "既定の学習設定が GPU 優先・同時実行 1 で有効なことを確かめる"},
    #   "処理": ["既定値の実行先が cuda、CPU フォールバックが不可、同時実行数が 1 か確かめる"]
    # }
    def test_config_defaults_are_valid(self) -> None:
        config = ns.NeuralSpecialistConfig()
        self.assertEqual(config.device, "cuda")
        self.assertFalse(config.allow_cpu_fallback)
        self.assertEqual(config.max_concurrent_jobs, 1)

    # {
    #   "責務": {"test_config_rejects_out_of_range": "範囲外・未知の値・同時実行数 2 以上を拒否することを確かめる"},
    #   "処理": ["学習率 0・無限大、反復 0、未知の実行先、同時実行数 2 を ValueError にする"]
    # }
    def test_config_rejects_out_of_range(self) -> None:
        bad_cases = [
            {"learning_rate": 0.0},
            {"learning_rate": float("inf")},
            {"epochs": 0},
            {"batch_size": 0},
            {"device": "tpu"},
            {"max_concurrent_jobs": 2},
        ]
        for kwargs in bad_cases:
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                ns.NeuralSpecialistConfig(**kwargs)

    # {
    #   "責務": {"test_resolve_device": "GPU の有無と CPU フォールバックの設定から実行先を決めることを確かめる"},
    #   "処理": [
    #     "GPU があれば cuda",
    #     "GPU が無くフォールバックが許されていれば cpu",
    #     "GPU が無くフォールバックも不可なら RuntimeError"
    #   ]
    # }
    def test_resolve_device(self) -> None:
        strict = ns.NeuralSpecialistConfig()
        self.assertEqual(strict.resolve_device(True), "cuda")
        with self.assertRaises(RuntimeError):
            strict.resolve_device(False)
        lenient = ns.NeuralSpecialistConfig(allow_cpu_fallback=True)
        self.assertEqual(lenient.resolve_device(False), "cpu")

    # {
    #   "責務": {"test_select_move_masks_illegal_and_breaks_ties": "合法手だけを候補にし、同点は文字列順で決めることを確かめる"},
    #   "処理": [
    #     "非合法手の高いスコアが選ばれないことを確かめる",
    #     "同点の合法手は文字列の順で最も小さい手が選ばれることを確かめる"
    #   ]
    # }
    def test_select_move_masks_illegal_and_breaks_ties(self) -> None:
        scores = {"m1": 0.5, "m2": 0.9, "m3": 0.9, "x9": 10.0}
        self.assertEqual(ns.select_move(scores, ["m1", "m2", "m3"]), "m2")
        self.assertEqual(ns.select_move(scores, ["m3", "m1"]), "m3")

    # {
    #   "責務": {"test_select_move_fallback_and_errors": "候補が無い時の None と、合法手の不正時の ValueError を確かめる"},
    #   "処理": [
    #     "スコアの無い合法手だけなら None",
    #     "NaN のスコアは候補から外れ、None になる",
    #     "合法手が空・重複なら ValueError"
    #   ]
    # }
    def test_select_move_fallback_and_errors(self) -> None:
        self.assertIsNone(ns.select_move({"x": 1.0}, ["m1"]))
        self.assertIsNone(ns.select_move({"m1": float("nan")}, ["m1"]))
        with self.assertRaises(ValueError):
            ns.select_move({}, [])
        with self.assertRaises(ValueError):
            ns.select_move({"m1": 1.0}, ["m1", "m1"])

    # {
    #   "責務": {"test_sample_weight_validation": "学習データの重みが負や無限大のとき拒否することを確かめる"},
    #   "処理": ["重み -1 と無限大を ValueError にし、0 は受け入れる"]
    # }
    def test_sample_weight_validation(self) -> None:
        self.assertEqual(ns.NnSample("p1", "m1", 0.0).weight, 0.0)
        with self.assertRaises(ValueError):
            ns.NnSample("p1", "m1", -1.0)
        with self.assertRaises(ValueError):
            ns.NnSample("p1", "m1", float("inf"))

    # {
    #   "責務": {"test_fit_records_sha256_and_predicts": "学習後に成果物の sha256 を記録し、推論器で着手を選ぶことを確かめる"},
    #   "処理": [
    #     "未学習の to_dict は None",
    #     "成果物の内容から求めた sha256 と件数・実行先が記録される",
    #     "推論器のスコアから合法手を選ぶ"
    #   ]
    # }
    def test_fit_records_sha256_and_predicts(self) -> None:
        content = b"fake-weights"
        model = ns.NeuralSpecialist(
            lambda pos, moves: {"m2": 1.0, "m1": 0.2},
            ns.NeuralSpecialistConfig(allow_cpu_fallback=True),
        )
        self.assertIsNone(model.to_dict())
        samples = [ns.NnSample("p1", "m1", 1.0), ns.NnSample("p2", "m2", 2.0)]
        with tempfile.TemporaryDirectory() as tmp:
            artifact = Path(tmp) / "weights.bin"
            record = model.fit(
                samples, self._fake_trainer(content), artifact, gpu_available=False
            )
            self.assertEqual(
                record.artifact_sha256, hashlib.sha256(content).hexdigest()
            )
            self.assertEqual(record.sample_count, 2)
            self.assertEqual(record.device, "cpu")
            self.assertEqual(model.to_dict()["artifact_sha256"], record.artifact_sha256)
        self.assertEqual(model.select_move("p9", ["m1", "m2"]), "m2")

    # {
    #   "責務": {"test_fit_failures": "学習データが空・成果物が無い・GPU が無く CPU も不可の時に失敗することを確かめる"},
    #   "処理": [
    #     "学習データが空なら ValueError",
    #     "学習器が成果物を書かなければ RuntimeError",
    #     "GPU が無く CPU フォールバックも不可なら RuntimeError で学習器を呼ばない"
    #   ]
    # }
    def test_fit_failures(self) -> None:
        model = ns.NeuralSpecialist(lambda pos, moves: {}, ns.NeuralSpecialistConfig())
        with tempfile.TemporaryDirectory() as tmp:
            artifact = Path(tmp) / "weights.bin"
            with self.assertRaises(ValueError):
                model.fit([], self._fake_trainer(b"x"), artifact, gpu_available=True)
            with self.assertRaises(RuntimeError):
                model.fit(
                    [ns.NnSample("p1", "m1", 1.0)],
                    lambda *args: None,
                    artifact,
                    gpu_available=True,
                )
            called = []
            with self.assertRaises(RuntimeError):
                model.fit(
                    [ns.NnSample("p1", "m1", 1.0)],
                    lambda *args: called.append(args),
                    artifact,
                    gpu_available=False,
                )
            self.assertEqual(called, [])


# {
#   "責務": {"NnFeatureConnectionTest": "NN の特徴量変換・推論器・学習器の接続を手計算の期待値で確かめる（#512）"},
#   "処理": ["変換の行列と検査を確かめる", "推論器が合法手だけのスコアを返すことを確かめる", "学習器が shard と成果物を経由して fit に繋がることを確かめる"],
#   "補足": ["将棋の名前を使わず、文字列の局面と着手で検査する", "torch と numpy は使わず、注入する関数で代用する"]
# }
class NnFeatureConnectionTest(unittest.TestCase):
    # {
    #   "責務": {"_encode": "局面の識別子から入力ベクトルを作る検査用の関数を作る"},
    #   "戻り値": {"encode": "2 次元の入力を返す関数"}
    # }
    @staticmethod
    def _encode(position_id: str):
        # 理由: 局面 p1 は (1, 0)、それ以外は (0, 1) とする手計算の値（#512）
        return [1.0, 0.0] if position_id == "p1" else [0.0, 1.0]

    # {
    #   "責務": {"_move_index": "着手の文字列から方策の番号を返す検査用の関数を作る"},
    #   "戻り値": {"move_index": "m1 は 0、m2 は 1、m3 は 2 を返す関数"}
    # }
    @staticmethod
    def _move_index(move: str) -> int:
        return {"m1": 0, "m2": 1, "m3": 2}[move]

    # {
    #   "責務": {"test_encode_samples_builds_one_hot_targets": "変換で x・one-hot の pi・v が手計算どおりになることを確かめる"},
    #   "処理": ["p1 と m2 の件で x=[1,0]、pi=[0,1,0]、v=値の 0.5 を確かめる"]
    # }
    def test_encode_samples_builds_one_hot_targets(self) -> None:
        spec = ns.NnFeatureSpec(input_dim=2, policy_dim=3)
        samples = [ns.NnSample("p1", "m2", 1.0), ns.NnSample("p2", "m3", 1.0)]
        xs, pis, vs = ns.encode_samples(
            samples, spec, self._encode, self._move_index, lambda s: 0.5
        )
        self.assertEqual(xs, [[1.0, 0.0], [0.0, 1.0]])
        self.assertEqual(pis, [[0.0, 1.0, 0.0], [0.0, 0.0, 1.0]])
        self.assertEqual(vs, [0.5, 0.5])

    # {
    #   "責務": {"test_encode_samples_rejects_invalid_input": "次元・番号・価値・重みの不正を拒否することを確かめる"},
    #   "処理": ["空の学習データ、入力次元の不一致、方策の範囲外、価値が無限大、重みが 1 でない件を ValueError にする"]
    # }
    def test_encode_samples_rejects_invalid_input(self) -> None:
        spec = ns.NnFeatureSpec(input_dim=2, policy_dim=3)
        ok = [ns.NnSample("p1", "m1", 1.0)]
        cases = [
            ([], self._encode, lambda s: 0.0),
            (ok, lambda p: [1.0], lambda s: 0.0),
            ([ns.NnSample("p1", "m1", 1.0)], self._encode, lambda s: float("inf")),
            ([ns.NnSample("p1", "m1", 2.0)], self._encode, lambda s: 0.0),
        ]
        for samples, encode, value_of in cases:
            with self.subTest(samples=samples), self.assertRaises(ValueError):
                ns.encode_samples(samples, spec, encode, self._move_index, value_of)
        with self.assertRaises(ValueError):
            ns.encode_samples(ok, spec, self._encode, lambda m: 3, lambda s: 0.0)

    # {
    #   "責務": {"test_nn_feature_spec_rejects_bad_dims": "次元が 0 以下・整数でない時を拒否することを確かめる"},
    #   "処理": ["次元 0、負の値、bool を ValueError にする"]
    # }
    def test_nn_feature_spec_rejects_bad_dims(self) -> None:
        for kwargs in (
            {"input_dim": 0, "policy_dim": 1},
            {"input_dim": 1, "policy_dim": -1},
            {"input_dim": True, "policy_dim": 1},
        ):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                ns.NnFeatureSpec(**kwargs)

    # {
    #   "責務": {"test_predictor_scores_only_legal_moves": "推論器が合法手だけのスコアを返し、fallback の合図を保つことを確かめる"},
    #   "処理": [
    #     "forward の固定ロジット [0.1, 0.9, 0.3] で m2 が選ばれることを確かめる",
    #     "スコアの対応が合法手だけであることを確かめる",
    #     "合法手の全てがロジットを持たない時は None を返すことを確かめる"
    #   ]
    # }
    def test_predictor_scores_only_legal_moves(self) -> None:
        spec = ns.NnFeatureSpec(input_dim=2, policy_dim=3)
        calls = []

        def forward(rows):
            calls.append(rows)
            return [[0.1, 0.9, 0.3]]

        predictor = ns.make_predictor(spec, self._encode, self._move_index, forward)
        scores = predictor("p1", ["m1", "m3"])
        self.assertEqual(scores, {"m1": 0.1, "m3": 0.3})
        self.assertEqual(calls, [[[1.0, 0.0]]])
        model = ns.NeuralSpecialist(predictor, ns.NeuralSpecialistConfig())
        self.assertEqual(model.select_move("p1", ["m1", "m3"]), "m3")
        self.assertEqual(model.select_move("p1", ["m2"]), "m2")

        def nan_forward(rows):
            return [[float("nan"), float("nan"), 0.0]]

        nan_predictor = ns.make_predictor(
            spec, self._encode, self._move_index, nan_forward
        )
        self.assertIsNone(
            ns.NeuralSpecialist(nan_predictor, ns.NeuralSpecialistConfig()).select_move(
                "p1", ["m1"]
            )
        )

    # {
    #   "責務": {"test_predictor_rejects_shape_mismatch": "forward の出力の次元や番号の範囲外を拒否することを確かめる"},
    #   "処理": ["出力が 2 次元のとき RuntimeError にする", "合法手の番号が範囲外なら ValueError にする"]
    # }
    def test_predictor_rejects_shape_mismatch(self) -> None:
        spec = ns.NnFeatureSpec(input_dim=2, policy_dim=3)
        short = ns.make_predictor(
            spec, self._encode, self._move_index, lambda rows: [[0.1, 0.2]]
        )
        with self.assertRaises(RuntimeError):
            short("p1", ["m1"])
        out_of_range = ns.make_predictor(
            spec, self._encode, lambda m: 5, lambda rows: [[0.1, 0.2, 0.3]]
        )
        with self.assertRaises(ValueError):
            out_of_range("p1", ["m1"])

    # {
    #   "責務": {"test_trainer_connects_shard_and_fit": "学習器が shard を書き、run_training を経て fit の記録に繋がることを確かめる"},
    #   "処理": [
    #     "write_shard と run_training の呼び出し内容（shard の場所・行数・実行先）を確かめる",
    #     "成果物の sha256 が記録されることを確かめる"
    #   ]
    # }
    def test_trainer_connects_shard_and_fit(self) -> None:
        spec = ns.NnFeatureSpec(input_dim=2, policy_dim=3)
        written = []
        trained = []

        def write_shard(path, x, pi, v):
            written.append((path, len(x), len(pi), len(v)))
            return path

        def run_training(shard_path, config, artifact_path, device):
            trained.append((shard_path, config.batch_size, device))
            artifact_path.write_bytes(b"weights")

        trainer = ns.make_trainer(
            spec,
            self._encode,
            self._move_index,
            lambda s: 0.0,
            write_shard,
            run_training,
        )
        config = ns.NeuralSpecialistConfig(device="cpu", allow_cpu_fallback=True)
        model = ns.NeuralSpecialist(lambda pos, moves: {}, config)
        with tempfile.TemporaryDirectory() as tmp:
            artifact = Path(tmp) / "weights.bin"
            record = model.fit(
                [ns.NnSample("p1", "m1", 1.0), ns.NnSample("p2", "m2", 1.0)],
                trainer,
                artifact,
                gpu_available=False,
            )
            self.assertEqual(written, [(Path(tmp) / "shard.npz", 2, 2, 2)])
            self.assertEqual(trained, [(Path(tmp) / "shard.npz", 256, "cpu")])
            self.assertEqual(record.sample_count, 2)
            self.assertEqual(
                record.artifact_sha256, hashlib.sha256(b"weights").hexdigest()
            )


# {
#   "責務": {"SfenFeatureTest": "SFEN から入力ベクトルを作る関数の次元・one-hot・持ち駒の枚数を確かめる"},
#   "処理": ["初期局面の次元と one-hot の個数を確かめる", "特定のマスと成駒の列を確かめる", "持ち駒の枚数の列を確かめる", "不正な SFEN を拒否することを確かめる"],
#   "補足": ["期待値は手計算で書く（マス番号は 段 × 9 + 筋の並び、チャンネルは先手 0〜13・後手 14〜27）"]
# }
class SfenFeatureTest(unittest.TestCase):
    # 初期局面（手番 b・持ち駒なし・1 手目）
    INITIAL = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"

    # {
    #   "責務": {"test_dimension_is_explicit_constant": "次元の定数が 2282（盤 2268 + 持ち駒 14）で、NnFeatureSpec に渡せることを確かめる"},
    #   "処理": ["定数の内訳を確かめる", "初期局面の長さが定数と一致することを確かめる", "NnFeatureSpec の input_dim に渡せることを確かめる"]
    # }
    def test_dimension_is_explicit_constant(self) -> None:
        self.assertEqual(ns.SFEN_BOARD_DIM, 2 * 14 * 81)
        self.assertEqual(ns.SFEN_HAND_DIM, 2 * 7)
        self.assertEqual(ns.SFEN_FEATURE_DIM, 2282)
        feature = ns.sfen_to_feature(self.INITIAL)
        self.assertEqual(len(feature), 2282)
        spec = ns.NnFeatureSpec(input_dim=ns.SFEN_FEATURE_DIM, policy_dim=3)
        self.assertEqual(spec.input_dim, 2282)

    # {
    #   "責務": {"test_initial_position_one_hot": "初期局面の盤上の one-hot が 40 個で、持ち駒の列が 0 であることを確かめる"},
    #   "処理": ["1.0 の個数が 40 か確かめる", "先手の歩と玉、後手の玉の位置を確かめる", "持ち駒の列が全て 0 か確かめる"]
    # }
    def test_initial_position_one_hot(self) -> None:
        feature = ns.sfen_to_feature(self.INITIAL)
        self.assertEqual(sum(1 for v in feature if v == 1.0), 40)
        self.assertTrue(all(v in (0.0, 1.0) for v in feature[: ns.SFEN_BOARD_DIM]))
        self.assertEqual(sum(feature[ns.SFEN_BOARD_DIM :]), 0.0)
        # 先手の歩: 7 段目（行 6）の 1 筋（列 0）→ マス 54、チャンネル 0（P）
        self.assertEqual(feature[0 * 81 + 54], 1.0)
        # 先手の玉: 9 段目（行 8）の 5 筋（列 4）→ マス 76、チャンネル 7（K）
        self.assertEqual(feature[7 * 81 + 76], 1.0)
        # 後手の玉: 1 段目（行 0）の 5 筋（列 4）→ マス 4、チャンネル 14 + 7 = 21
        self.assertEqual(feature[21 * 81 + 4], 1.0)

    # {
    #   "責務": {"test_promoted_piece_and_hand_counts": "成駒の列と持ち駒の枚数の列の位置を確かめる"},
    #   "処理": ["後手の成りの龍（+r）が 1 段目の 9 筋（左端）のマス 0 に立つことを確かめる", "持ち駒 2P（先手）と 3p（後手）の列と合計を確かめる"]
    # }
    def test_promoted_piece_and_hand_counts(self) -> None:
        # 後手の龍: 1 段目（行 0）の左端（列 0）→ マス 0、後手の成駒 13 番目（チャンネル 14 + 13 = 27）
        feature = ns.sfen_to_feature("+r3k4/9/9/9/9/9/9/9/4K4 b 2P3p 1")
        self.assertEqual(feature[27 * 81 + 0], 1.0)
        # 持ち駒: 先手の歩は 2（列 2268）、後手の歩は 3（列 2268 + 7）
        self.assertEqual(feature[ns.SFEN_BOARD_DIM + 0], 2.0)
        self.assertEqual(feature[ns.SFEN_BOARD_DIM + 7], 3.0)
        self.assertEqual(sum(feature[ns.SFEN_BOARD_DIM :]), 5.0)

    # {
    #   "責務": {"test_invalid_sfen_is_rejected": "欄・段・マス・駒・持ち駒の不正を拒否することを確かめる"},
    #   "処理": ["欄の数が 4 でない時を拒否する", "段が 9 でない時を拒否する", "段のマス数が 9 でない時を拒否する", "未知の駒と持ち駒の上限超過を拒否する", "持ち駒の重複と成駒の持ち駒を拒否する"],
    #   "エラー": {"ValueError": "各不正な入力で発生することを期待する"}
    # }
    def test_invalid_sfen_is_rejected(self) -> None:
        empty = "9/9/9/9/9/9/9/9/9"
        cases = [
            f"{empty} b -",
            "9/9/9/9/9/9/9/9 b - 1",
            "8/9/9/9/9/9/9/9/9 b - 1",
            "9/9/9/9/9/9/9/9/x8 b - 1",
            f"{empty} b 19P - 1",
            f"{empty} b 2P2P - 1",
            f"{empty} b +P - 1",
            f"{empty} b 2 - 1",
        ]
        for sfen in cases:
            with self.subTest(sfen=sfen), self.assertRaises(ValueError):
                ns.sfen_to_feature(sfen)


if __name__ == "__main__":
    unittest.main()
