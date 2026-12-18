"""yuki_train.py の学習本体（SGD・混合教師・検証分割・量子化保存）を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_train as train  # noqa: E402
from yuki_nnue import load_network  # noqa: E402
from yuki_quantize import FloatNet  # noqa: E402


# {
#   "責務": {"make_fixture": "一時フォルダに学習設定と教師データ（target または targets を持つ）を書く"},
#   "処理": ["局面 8 件を書く（target 形式と混合形式）", "設定 JSON を書く"],
#   "引数": {"folder": "作成先フォルダ", "mixed": "True なら targets 形式で書く"},
#   "戻り値": {"config": "設定ファイルのパス"}
# }
def make_fixture(folder: Path, mixed: bool) -> Path:
    rows = []
    for index in range(8):
        features = [index % 4, 4 + (index % 3)]
        value = 40 * (index % 4) - 60
        if mixed:
            rows.append({"features": features, "targets": {"search_result": value, "game_result": value + 20}})
        else:
            rows.append({"features": features, "target": value})
    (folder / "samples.jsonl").write_text("\n".join(json.dumps(r) for r in rows) + "\n", encoding="utf-8")
    config = {
        "format": "kadoka.yuki_train_config.v1",
        "feature_count": 8,
        "hidden_size": 4,
        "qa": 127,
        "init_seed": 11,
        "init_range": 20,
        "teacher": "search_result",
        "data": "samples.jsonl",
    }
    path = folder / "train.json"
    path.write_text(json.dumps(config), encoding="utf-8")
    return path


# {
#   "責務": {"make_args": "run に渡す引数の名前空間を作る"},
#   "処理": ["設定・出力先・学習条件を並べる"],
#   "引数": {"config": "設定ファイル", "out": "出力先", "mix": "混合の指定または None", "epochs": "エポック数", "lr": "学習率", "valid_count": "検証の件数"},
#   "戻り値": {"args": "argparse.Namespace 相当"}
# }
def make_args(config: Path, out: Path, mix: str | None, epochs: int, lr: float, valid_count: int, init: Path | None = None):
    import argparse
    return argparse.Namespace(config=config, out=out, init=init, mix=mix, epochs=epochs, lr=lr, valid_count=valid_count)


class TrainRunTest(unittest.TestCase):
    # {
    #   "責務": {"test_sgd_reduces_loss": "学習でエポックごとの平均二乗誤差が下がることを確かめる"},
    #   "処理": ["一時フォルダに設定を作る", "10 エポック学習する", "最後の損失が最初より小さいことを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_sgd_reduces_loss(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            config = make_fixture(folder, mixed=False)
            network, record = train.run(make_args(config, folder / "net.json", None, 10, 1e-4, 0))
            self.assertEqual(len(record["losses"]), 10)
            self.assertLess(record["losses"][-1], record["losses"][0])
            self.assertIsNone(record["quantization"])
            self.assertEqual(network.feature_count, 8)

    # {
    #   "責務": {"test_training_is_deterministic": "同じ設定と seed なら同じ損失と同じ重みになることを確かめる"},
    #   "処理": ["同じ条件で 2 回学習する", "損失と重みを比べる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_training_is_deterministic(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            config = make_fixture(folder, mixed=False)
            first, record_a = train.run(make_args(config, folder / "a.json", None, 5, 1e-4, 0))
            second, record_b = train.run(make_args(config, folder / "b.json", None, 5, 1e-4, 0))
            self.assertEqual(record_a["losses"], record_b["losses"])
            self.assertEqual(first.feature_weights, second.feature_weights)

    # {
    #   "責務": {"test_mix_and_validation_split": "混合教師の target と末尾の検証分割、量子化誤差の記録を確かめる"},
    #   "処理": ["targets 形式で mix を指定して学習する", "検証 2 件と学習 6 件に分かれることを確かめる", "量子化誤差が記録されることを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_mix_and_validation_split(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            config = make_fixture(folder, mixed=True)
            _, record = train.run(make_args(config, folder / "m.json", "search_result=1,game_result=1", 3, 1e-4, 2))
            self.assertEqual(record["train_count"], 6)
            self.assertEqual(record["valid_count"], 2)
            self.assertIsNotNone(record["quantization"])
            self.assertEqual(record["mix"], {"search_result": 1, "game_result": 1})

    # {
    #   "責務": {"test_rejects_bad_lr_and_init_mismatch": "学習率・エポック数・初期重みの形が不正なら拒否することを確かめる"},
    #   "処理": ["lr=0 と epochs=0 を拒否する", "形の違う --init を拒否する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_rejects_bad_lr_and_init_mismatch(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            config = make_fixture(folder, mixed=False)
            with self.assertRaises(train.TrainRunError):
                train.run(make_args(config, folder / "x.json", None, 1, 0.0, 0))
            with self.assertRaises(train.TrainRunError):
                train.run(make_args(config, folder / "x.json", None, 0, 1e-4, 0))
            from yuki_nnue import Network, save_network
            other = Network(feature_count=8, hidden_size=5, qa=127, feature_weights=[[0] * 5] * 8,
                            feature_bias=[0] * 5, output_weights=[0] * 5, output_bias=0)
            save_network(other, folder / "other.json")
            with self.assertRaises(train.TrainRunError):
                train.run(make_args(config, folder / "x.json", None, 1, 1e-4, 0, init=folder / "other.json"))

    # {
    #   "責務": {"test_main_writes_loadable_network": "CLI が整数の重みを新規に書き、読めることを確かめる"},
    #   "処理": ["main を実行する", "出力を読んで形を比べる", "既存の出力先は拒否する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_main_writes_loadable_network(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            config = make_fixture(folder, mixed=False)
            out = folder / "trained.json"
            argv = ["--config", str(config), "--out", str(out), "--epochs", "2", "--lr", "0.0001", "--valid-count", "0"]
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(train.main(argv), 0)
            self.assertEqual(load_network(out).hidden_size, 4)
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(train.main(argv), 3)

    # {
    #   "責務": {"test_float_from_network_roundtrip": "整数の重みから浮動小数へ変えて量子化すると元に戻ることを確かめる"},
    #   "処理": ["init_network で重みを作る", "浮動小数へ変えて量子化する", "重みが一致することを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_float_from_network_roundtrip(self) -> None:
        from yuki_quantize import quantize_network
        from yuki_nnue import Network
        network = Network(feature_count=2, hidden_size=2, qa=100, feature_weights=[[3, -4], [50, 7]],
                          feature_bias=[1, 2], output_weights=[5, -6], output_bias=9)
        net = train.float_from_network(network)
        self.assertIsInstance(net, FloatNet)
        back = quantize_network(net)
        self.assertEqual(back.feature_weights, network.feature_weights)
        self.assertEqual(back.feature_bias, network.feature_bias)
        self.assertEqual(back.output_weights, network.output_weights)
        self.assertEqual(back.output_bias, network.output_bias)


if __name__ == "__main__":
    unittest.main()
