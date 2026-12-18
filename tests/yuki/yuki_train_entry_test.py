"""yuki_train_entry.py の学習設定・教師データの検査と、未学習の初期重みの作成を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/yuki を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_train_entry as entry  # noqa: E402
from yuki_train_entry import TrainConfigError  # noqa: E402


# {
#   "責務": {"write_config": "一時フォルダに学習設定と教師データを書き出す"},
#   "処理": ["教師データ（3 局面）を書く", "設定 JSON を書く", "上書きする項目を反映する"],
#   "引数": {"folder": "作成先フォルダ", "overrides": "設定を上書きする項目"},
#   "戻り値": {"path": "設定ファイルのパス"}
# }
def write_config(folder: Path, overrides: dict | None = None) -> Path:
    samples = [
        {"features": [0, 3], "target": 10},
        {"features": [], "target": -4},
        {"features": [5], "target": 0},
    ]
    (folder / "samples.jsonl").write_text("\n".join(json.dumps(s) for s in samples) + "\n", encoding="utf-8")
    config = {
        "format": "kadoka.yuki_train_config.v1",
        "feature_count": 6,
        "hidden_size": 4,
        "qa": 127,
        "init_seed": 17,
        "init_range": 50,
        "teacher": "search_result",
        "data": "samples.jsonl",
    }
    config.update(overrides or {})
    path = folder / "train.json"
    path.write_text(json.dumps(config, ensure_ascii=False), encoding="utf-8")
    return path


class TrainEntryTest(unittest.TestCase):
    # {
    #   "責務": {"test_load_config_resolves_data": "設定を読み、教師データの場所を設定ファイル基準で解決することを確かめる"},
    #   "処理": ["正しい設定を読む", "data が設定と同じフォルダの絶対パスになることを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_load_config_resolves_data(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            config = entry.load_config(write_config(Path(tmp)))
            self.assertEqual(config["data"], (Path(tmp) / "samples.jsonl").resolve())

    # {
    #   "責務": {"test_load_config_rejects_bad_values": "項目の不足・未知・教師名・範囲外の値を拒否することを確かめる"},
    #   "処理": ["不正な設定を順に書いて読む", "TrainConfigError になることを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_load_config_rejects_bad_values(self) -> None:
        cases = [
            {"teacher": "unknown_teacher"},
            {"feature_count": 0},
            {"qa": 40000},
            {"init_seed": -1},
            {"unknown": 1},
            {"format": "other"},
        ]
        with tempfile.TemporaryDirectory() as tmp:
            for overrides in cases:
                with self.subTest(overrides=overrides):
                    path = write_config(Path(tmp), overrides)
                    with self.assertRaises(TrainConfigError):
                        entry.load_config(path)

    # {
    #   "責務": {"test_check_samples_counts_and_rejects": "正しい教師データの件数を数え、不正な特徴番号と重複を拒否することを確かめる"},
    #   "処理": ["正しいデータの件数 3 を確かめる", "範囲外・重複・target 欠落を拒否することを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_check_samples_counts_and_rejects(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            config = entry.load_config(write_config(folder))
            self.assertEqual(entry.check_samples(config["data"], 6), 3)
            bad_range = folder / "range.jsonl"
            bad_range.write_text('{"features": [9], "target": 1}\n', encoding="utf-8")
            with self.assertRaises(TrainConfigError):
                entry.check_samples(bad_range, 6)
            duplicate = folder / "dup.jsonl"
            duplicate.write_text('{"features": [1, 1], "target": 1}\n', encoding="utf-8")
            with self.assertRaises(TrainConfigError):
                entry.check_samples(duplicate, 6)
            no_target = folder / "no_target.jsonl"
            no_target.write_text('{"features": [1]}\n', encoding="utf-8")
            with self.assertRaises(TrainConfigError):
                entry.check_samples(no_target, 6)

    # {
    #   "責務": {"test_init_network_is_deterministic": "同じ seed で同じ初期重みになり、違う seed では違う重みになることを確かめる"},
    #   "処理": ["同じ設定で2回作って比べる", "seed を変えて比べる", "バイアスが 0 であることを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_init_network_is_deterministic(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            config = entry.load_config(write_config(Path(tmp)))
            first = entry.init_network(config)
            second = entry.init_network(config)
            self.assertEqual(first.feature_weights, second.feature_weights)
            other = entry.init_network({**config, "init_seed": 18})
            self.assertNotEqual(first.feature_weights, other.feature_weights)
            self.assertEqual(first.feature_bias, [0, 0, 0, 0])
            self.assertEqual(first.output_bias, 0)

    # {
    #   "責務": {"test_cli_check_and_init": "CLI の check が計画を表示し、init が新規ファイルだけを書くことを確かめる"},
    #   "処理": ["check の終了コードと計画の parameter_count を確かめる", "init で重みを書き、既存の出力先を拒否することを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_cli_check_and_init(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            config = write_config(folder)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(entry.main(["check", "--config", str(config)]), 0)
            plan = json.loads(out.getvalue())
            self.assertEqual(plan["parameter_count"], 6 * 4 + 2 * 4 + 1)
            self.assertEqual(plan["sample_count"], 3)
            weights = folder / "init.json"
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(entry.main(["init", "--config", str(config), "--out", str(weights)]), 0)
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(entry.main(["init", "--config", str(config), "--out", str(weights)]), 3)


if __name__ == "__main__":
    unittest.main()
