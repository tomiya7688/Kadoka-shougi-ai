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
#   "責務": {"NeuralRunnerAndEvalTest": "1 コア指定の runner の受け口と、学習前後の評価の試験を行う"},
#   "処理": ["runner の環境変数（1 スレッド）を確かめる", "runner 経由の学習の往復を確かめる", "runner の失敗を確かめる", "学習前後の一致率の比較を確かめる"],
#   "補足": ["runner は sys.executable の小さな検査用スクリプトで代用する（GPU 学習の本体は使わない、#512）"]
# }
class NeuralRunnerAndEvalTest(unittest.TestCase):
    # {
    #   "責務": {"_write_runner": "入力を検査し、成果物に件数・実行先・スレッド数を書く検査用 runner を作る"},
    #   "引数": {"path": "作成するスクリプトの場所"},
    #   "副作用": ["path にスクリプトを書く"]
    # }
    @staticmethod
    def _write_runner(path: Path) -> None:
        path.write_text(
            "\n".join(
                [
                    "import os, pathlib, sys",
                    "args = sys.argv[1:]",
                    "opts = dict(zip(args[0::2], args[1::2]))",
                    "lines = pathlib.Path(opts['--samples']).read_text(encoding='utf-8').splitlines()",
                    "threads = os.environ.get('OMP_NUM_THREADS', '')",
                    "text = f\"{len(lines)}:{opts['--device']}:{threads}\"",
                    "pathlib.Path(opts['--artifact']).write_text(text, encoding='utf-8')",
                ]
            ),
            encoding="utf-8",
        )

    # {
    #   "責務": {"test_runner_environ_pins_one_thread": "runner の環境変数がスレッド数 1 と作業ディレクトリを指すことを確かめる"},
    #   "処理": ["元の環境変数を空にして runner_environ を呼ぶ", "BLAS・OpenMP 系と メモリ上限・作業ディレクトリの値を確かめる"]
    # }
    def test_runner_environ_pins_one_thread(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp) / "work"
            environ = ns.runner_environ(work, base_environ={})
            self.assertEqual(environ["OMP_NUM_THREADS"], "1")
            self.assertEqual(environ["OPENBLAS_NUM_THREADS"], "1")
            self.assertEqual(environ["MKL_NUM_THREADS"], "1")
            self.assertEqual(
                environ["KADOKA_MEMORY_LIMIT_MB"], str(ns.RUNNER_MEMORY_MB)
            )
            self.assertEqual(environ["KADOKA_WORK_DIR"], str(work))
            self.assertTrue(work.is_dir())

    # {
    #   "責務": {"test_runner_trainer_round_trip": "runner 経由の学習で入力・実行先・スレッド数が渡り、記録が残ることを確かめる"},
    #   "処理": ["2 件の学習データで fit を呼ぶ", "記録の件数・実行先・sha256 を確かめる", "作業ディレクトリに入力と設定が書かれたことを確かめる"]
    # }
    def test_runner_trainer_round_trip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            runner = tmp_path / "runner.py"
            self._write_runner(runner)
            work = tmp_path / "work"
            trainer = ns.make_runner_trainer([sys.executable, str(runner)], work)
            model = ns.NeuralSpecialist(
                lambda pos, moves: {}, ns.NeuralSpecialistConfig()
            )
            artifact = tmp_path / "out" / "weights.txt"
            artifact.parent.mkdir()
            samples = [ns.NnSample("p1", "m1", 1.0), ns.NnSample("p2", "m2", 0.5)]
            record = model.fit(samples, trainer, artifact, gpu_available=True)
            self.assertEqual(artifact.read_text(encoding="utf-8"), "2:cuda:1")
            self.assertEqual(record.sample_count, 2)
            self.assertEqual(record.device, "cuda")
            self.assertEqual(
                record.artifact_sha256,
                hashlib.sha256(artifact.read_bytes()).hexdigest(),
            )
            self.assertTrue((work / "samples.jsonl").is_file())
            self.assertTrue((work / "config.json").is_file())

    # {
    #   "責務": {"test_runner_trainer_failures": "runner の失敗と空のコマンドを拒否することを確かめる"},
    #   "処理": ["終了コード 3 の runner で RuntimeError になり成果物が無いことを確かめる", "空のコマンドで ValueError になることを確かめる"]
    # }
    def test_runner_trainer_failures(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            failing = [sys.executable, "-c", "import sys; sys.exit(3)"]
            trainer = ns.make_runner_trainer(failing, tmp_path / "work")
            model = ns.NeuralSpecialist(
                lambda pos, moves: {}, ns.NeuralSpecialistConfig()
            )
            artifact = tmp_path / "weights.txt"
            with self.assertRaises(RuntimeError):
                model.fit(
                    [ns.NnSample("p1", "m1", 1.0)],
                    trainer,
                    artifact,
                    gpu_available=True,
                )
            self.assertFalse(artifact.exists())
            with self.assertRaises(ValueError):
                ns.make_runner_trainer([], tmp_path / "work")

    # {
    #   "責務": {"test_eval_case_validation": "評価局面の不正（合法手が空・正解が合法手に無い）を拒否することを確かめる"},
    #   "処理": ["合法手が空の EvalCase と正解が無い EvalCase で ValueError になることを確かめる", "評価局面が空の比較で ValueError になることを確かめる"]
    # }
    def test_eval_case_validation(self) -> None:
        with self.assertRaises(ValueError):
            ns.EvalCase("p", (), "a")
        with self.assertRaises(ValueError):
            ns.EvalCase("p", ("a",), "b")
        with self.assertRaises(ValueError):
            ns.compare_before_after(lambda p, m: m[0], lambda p, m: m[0], [])

    # {
    #   "責務": {"test_before_after_report": "学習前後の一致率と差が手計算と一致することを確かめる"},
    #   "処理": [
    #     "学習前は先頭の合法手を選ぶ（2 件中 1 件一致の 0.5）",
    #     "学習後は NeuralSpecialist の選択器で 2 件とも一致する（1.0）",
    #     "差は 0.5、件数は 2 になることを確かめる",
    #     "None を返す選択器は不一致として数えることを確かめる"
    #   ]
    # }
    def test_before_after_report(self) -> None:
        cases = [
            ns.EvalCase("c1", ("a", "b"), "a"),
            ns.EvalCase("c2", ("x", "y"), "y"),
        ]
        before = lambda pos, moves: moves[0]  # noqa: E731
        model = ns.NeuralSpecialist(
            lambda pos, moves: {"a": 1.0, "b": 0.0, "x": 0.0, "y": 1.0},
            ns.NeuralSpecialistConfig(),
        )
        report = ns.compare_before_after(before, model.select_move, cases)
        self.assertEqual(report.case_count, 2)
        self.assertAlmostEqual(report.before_accuracy, 0.5)
        self.assertAlmostEqual(report.after_accuracy, 1.0)
        self.assertAlmostEqual(report.delta, 0.5)
        none_accuracy = ns.evaluate_accuracy(lambda pos, moves: None, cases)
        self.assertAlmostEqual(none_accuracy, 0.0)


if __name__ == "__main__":
    unittest.main()
