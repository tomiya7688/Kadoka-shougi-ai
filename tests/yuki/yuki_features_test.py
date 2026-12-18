"""yuki_features.py の特徴抽出を確かめる unittest。C++ の kadoka_yuki_cli が指定されていれば、特徴と評価値が C++ と一致することも確かめる。"""

from __future__ import annotations

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_features  # noqa: E402
import yuki_nnue  # noqa: E402

START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
SAMPLES = [
    START,
    "lns2g1n1/1rk5l/pppp1+B1pp/G3p1b2/6p2/1PP6/P3PPPPP/4GG1RL/LNS2KSN1 w SPp 30",
    "4k4/9/9/9/9/9/9/9/4K4 w 2P 1",
    "8k/9/8P/9/9/9/9/9/K8 b G 1",
    "l6nl/5+P1gk/2np1S3/p1p4Pp/3P2Sp1/1PPb2P1P/P5GS1/R8/LN4bKL w RGgsn5p 1",
]


# {
#   "責務": {"cli_path": "環境変数 KADOKA_YUKI_CLI が指す C++ コマンドを返す"},
#   "処理": ["環境変数を読む"],
#   "引数": {},
#   "戻り値": {"path": "コマンドのパス。未指定なら None"}
# }
def cli_path() -> str | None:
    return os.environ.get("KADOKA_YUKI_CLI")


class YukiFeaturesTest(unittest.TestCase):
    def test_start_position_has_114_features(self) -> None:
        features = yuki_features.collect_features(START)
        self.assertEqual(len(features), 114)
        self.assertEqual(len(set(features)), 114)
        self.assertTrue(all(0 <= f < yuki_features.FEATURE_COUNT for f in features))

    def test_hand_thermometer_and_side(self) -> None:
        features = yuki_features.collect_features("4k4/9/9/9/9/9/9/9/4K4 w 2P 1")
        self.assertEqual(len(features), 3)
        self.assertIn(yuki_features.SIDE_FEATURE, features)

    def test_bad_sfen_is_rejected(self) -> None:
        for bad in ("", "9/9/9 b -", "lnsgkgsnl/9/9/9/9/9/9/9 b - 1", "9/9/9/9/9/9/9/9/9 x - 1"):
            with self.assertRaises(yuki_features.FeatureError):
                yuki_features.collect_features(bad)

    def test_target_sign_follows_side_to_move(self) -> None:
        black = yuki_features.sample_from_row({"sfen": START, "targets": {"a": 120}})
        white = yuki_features.sample_from_row({"sfen": SAMPLES[2], "targets": {"a": 120}})
        self.assertEqual(black["targets"]["a"], 120)
        self.assertEqual(white["targets"]["a"], -120)

    def test_dataset_cli_refuses_overwrite(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "in.jsonl"
            source.write_text(json.dumps({"sfen": START, "targets": {"a": 5}}) + "\n", encoding="utf-8")
            out = Path(folder) / "out.jsonl"
            self.assertEqual(yuki_features.main(["dataset", "--input", str(source), "--out", str(out)]), 0)
            self.assertEqual(json.loads(out.read_text(encoding="utf-8"))["targets"], {"a": 5})
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(yuki_features.main(["dataset", "--input", str(source), "--out", str(out)]), 3)

    def test_fixed_positions_keep_sfen_and_label(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "in.jsonl"
            source.write_text(json.dumps({"sfen": SAMPLES[2], "targets": {"search_result": 50}}) + "\n", encoding="utf-8")
            out = Path(folder) / "fixed.jsonl"
            with contextlib.redirect_stdout(io.StringIO()):
                code = yuki_features.main(["fixed", "--input", str(source), "--target", "search_result", "--out", str(out)])
            self.assertEqual(code, 0)
            row = json.loads(out.read_text(encoding="utf-8"))
            self.assertEqual((row["id"], row["sfen"], row["label"]), ("fixed-0001", SAMPLES[2], -50))
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(yuki_features.main(["fixed", "--input", str(source), "--target", "missing", "--out", str(Path(folder) / "x.jsonl")]), 3)

    def test_clip_cp(self) -> None:
        row = {"sfen": START, "targets": {"a": 5000, "b": -5000}}
        self.assertEqual(yuki_features.sample_from_row(row, 1500)["targets"], {"a": 1500, "b": -1500})

    def test_matches_cpp_features_and_evaluation(self) -> None:
        cli = cli_path()
        if cli is None:
            # C++ との一致は ctest（kadoka_yuki_feature_parity_test）が KADOKA_YUKI_CLI を渡して必ず実行する。単体実行ではビルド済みの実体が無いので飛ばす。
            self.skipTest("KADOKA_YUKI_CLI 未指定のため C++ との一致は ctest 側で確かめます")
        with tempfile.TemporaryDirectory() as folder:
            net = yuki_nnue.Network(
                feature_count=yuki_features.FEATURE_COUNT,
                hidden_size=4,
                qa=100,
                feature_weights=[[(f * 7 + j * 13) % 41 - 20 for j in range(4)] for f in range(yuki_features.FEATURE_COUNT)],
                feature_bias=[50, 40, 60, 30],
                output_weights=[100, -80, 60, 20],
                output_bias=15,
            )
            weights = Path(folder) / "network.json"
            yuki_nnue.save_network(net, weights)
            for sfen in SAMPLES:
                features = yuki_features.collect_features(sfen)
                out = subprocess.run([cli, "features", "--sfen", sfen], capture_output=True, text=True, check=True).stdout
                self.assertEqual(json.loads(out)["features"], features, sfen)
                ev = subprocess.run([cli, "eval", "--weights", str(weights), "--sfen", sfen], capture_output=True, text=True, check=True).stdout
                self.assertEqual(json.loads(ev)["raw_black"], net.evaluate_features(features), sfen)


if __name__ == "__main__":
    unittest.main()
