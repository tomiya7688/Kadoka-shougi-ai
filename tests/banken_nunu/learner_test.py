"""tools/banken_nunu/learner.py の unittest（N 局ごとの判定、データの元の選択、自動選択、結果の記録）。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

try:
    import torch
except ImportError:  # torch 未導入では学習の検査を飛ばす。導入は install_backend.sh（Issue #428）
    torch = None

from banken_nunu import learner  # noqa: E402
from learning_core.dataset_stream import write_shard  # noqa: E402

NEEDS_TORCH = unittest.skipIf(torch is None, "torch が未導入（Issue #428: install_backend.sh で導入）")
SHAPE = (3, 4, 4)
IN_DIM = 3 * 4 * 4
POLICY_DIM = 5


# {
#   "責務": {"_make_shards": "学習用の npz シャードを作る（入力・方策目標・価値目標）"},
#   "処理": ["行数 rows の乱数の x・正規化した pi・v を作り、write_shard で書く"],
#   "引数": {"directory": "置き場", "names": "ファイル名の列", "rows": "1 シャードの行数", "seed": "乱数の seed"},
#   "戻り値": {"paths": "書いたパスの列"}
# }
def _make_shards(directory: Path, names: list, rows: int, seed: int) -> list:
    rng = np.random.default_rng(seed)
    paths = []
    for name in names:
        x = rng.random((rows, IN_DIM), dtype=np.float32)
        pi = rng.random((rows, POLICY_DIM), dtype=np.float32)
        pi /= pi.sum(axis=1, keepdims=True)
        v = rng.uniform(-1, 1, size=rows).astype(np.float32)
        paths.append(write_shard(directory / name, x, pi, v))
    return paths


class SettingsTest(unittest.TestCase):
    # {
    #   "責務": {"test_validate": "学習設定の不正を拒否する"},
    #   "処理": ["既定値は有効", "未知の data_policy・0 局・範囲外の割合を検出する"]
    # }
    def test_validate(self) -> None:
        self.assertEqual(learner.validate_settings(learner.LearnerSettings()), [])
        self.assertTrue(learner.validate_settings(learner.LearnerSettings(data_policy="unknown")))
        self.assertTrue(learner.validate_settings(learner.LearnerSettings(every_n_games=0)))
        self.assertTrue(learner.validate_settings(learner.LearnerSettings(valid_percent=100)))

    # {
    #   "責務": {"test_turn": "N 局ごとの判定を確かめる"},
    #   "処理": ["0 局では学習しない", "N の倍数の局数で学習する"]
    # }
    def test_turn(self) -> None:
        s = learner.LearnerSettings(every_n_games=3)
        self.assertFalse(learner.is_training_turn(s, 0))
        self.assertFalse(learner.is_training_turn(s, 2))
        self.assertTrue(learner.is_training_turn(s, 3))
        self.assertTrue(learner.is_training_turn(s, 6))


class SelectionTest(unittest.TestCase):
    # {
    #   "責務": {"test_split_is_stable": "シャードの振り分けが同じ入力で同じ結果になり、両方に分かれることを確かめる"},
    #   "処理": ["同じ名前の並びで2回分けて一致を確かめる", "検証と学習の両方に入ることを確かめる"]
    # }
    def test_split_is_stable(self) -> None:
        paths = [Path(f"/x/shard_{i:03d}.npz") for i in range(40)]
        a = learner.split_shards(paths, 25)
        b = learner.split_shards(paths, 25)
        self.assertEqual(a, b)
        self.assertTrue(a[0] and a[1])

    # {
    #   "責務": {"test_random_subset": "リーグ内のランダムな一部を seed で決め、同じ seed なら同じ結果になることを確かめる"},
    #   "処理": ["割合どおりの個数を取る", "同じ seed は同じ結果", "1 件でも空にならない"]
    # }
    def test_random_subset(self) -> None:
        paths = [Path(f"/x/s{i}.npz") for i in range(10)]
        self.assertEqual(len(learner.random_subset(paths, 30, 1)), 3)
        self.assertEqual(learner.random_subset(paths, 30, 1), learner.random_subset(paths, 30, 1))
        self.assertEqual(len(learner.random_subset(paths[:1], 1, 1)), 1)


@NEEDS_TORCH
class RunLearningTest(unittest.TestCase):
    # {
    #   "責務": {"_dirs": "リーグと自分の対局の npz を一時ディレクトリに作る"},
    #   "処理": ["league と self に 12 件ずつ書き、検証と学習の両方に入るようにする"],
    #   "引数": {"root": "一時ディレクトリ"},
    #   "戻り値": {"dirs": "DataDirs"}
    # }
    def _dirs(self, root: Path) -> learner.DataDirs:
        names = [f"part_{i:03d}.npz" for i in range(12)]
        _make_shards(root / "league", names, 16, 1)
        _make_shards(root / "self", names, 16, 2)
        return learner.DataDirs(root / "league", root / "self")

    # {
    #   "責務": {"test_not_due": "学習の時点でなければ何もせず None を返す"},
    #   "処理": ["終局数が N の倍数でないとき None になり、出力が作られないことを確かめる"]
    # }
    def test_not_due(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            out = root / "out"
            record = learner.run_learning(learner.LearnerSettings(every_n_games=5, data_policy="league_all"), self._dirs(root), out, 4, "t1")
            self.assertIsNone(record)
            self.assertFalse(out.exists())

    # {
    #   "責務": {"test_league_all_run": "リーグ全体のデータで学習し、結果 JSON に出所と縄張りが残ることを確かめる"},
    #   "処理": ["league_all で学習する", "data_policy・territory_id・チェックポイントと結果 JSON の存在を確かめる"]
    # }
    def test_league_all_run(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            out = root / "out"
            settings = learner.LearnerSettings(every_n_games=5, data_policy="league_all", valid_percent=25)
            record = learner.run_learning(settings, self._dirs(root), out, 5, "t1")
            self.assertIsNotNone(record)
            self.assertEqual(record["data_policy"], "league_all")
            self.assertEqual(record["territory_id"], "t1")
            self.assertTrue((out / "checkpoint.npz").exists())
            saved = json.loads((out / learner.RESULT_NAME).read_text(encoding="utf-8"))
            self.assertTrue(saved["result"]["completed"])
            self.assertEqual(set(saved["result"]["history"][0]["rows_by_source"]), {"light_league", "official_league"})

    # {
    #   "責務": {"test_auto_selects_lowest_validation_loss": "自動選択が全候補の損失を測り、最小の候補を選ぶことを確かめる"},
    #   "処理": ["auto で学習する", "探針の損失が 3 候補分あり、選んだ候補がその最小であることを確かめる"]
    # }
    def test_auto_selects_lowest_validation_loss(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            out = root / "out"
            settings = learner.LearnerSettings(every_n_games=1, data_policy="auto", valid_percent=25)
            record = learner.run_learning(settings, self._dirs(root), out, 1, "t1")
            probes = record["probe_losses"]
            self.assertEqual(set(probes), set(learner.AUTO_CANDIDATES))
            best = min(learner.AUTO_CANDIDATES, key=lambda n: (probes[n], learner.AUTO_CANDIDATES.index(n)))
            self.assertEqual(record["data_policy"], best)

    # {
    #   "責務": {"test_acceleration": "高速化の設定が有効になり、結果 JSON に残ることを確かめる"},
    #   "処理": ["CPU では非正規化数の扱いが有効になる", "学習の記録に acceleration が入る", "bf16 の混合精度は CPU では使わない"]
    # }
    def test_acceleration(self) -> None:
        device = learner.resolve_device("cpu")
        effective = learner.configure_acceleration(device)
        self.assertEqual(effective["device"], "cpu")
        self.assertTrue(effective["flush_denormal"])
        self.assertFalse(effective["amp_bf16"])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            settings = learner.LearnerSettings(every_n_games=1, data_policy="league_all", valid_percent=25)
            record = learner.run_learning(settings, self._dirs(root), root / "out", 1, "t1", device=device)
            self.assertEqual(record["acceleration"]["device"], "cpu")

    # {
    #   "責務": {"test_invalid_settings_rejected": "不正な設定で学習を始めないことを確かめる"},
    #   "処理": ["未知の data_policy で ValueError になることを確かめる"]
    # }
    def test_invalid_settings_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with self.assertRaises(ValueError):
                learner.run_learning(learner.LearnerSettings(data_policy="bad"), self._dirs(root), root / "o", 1, "t1")


if __name__ == "__main__":
    unittest.main()
