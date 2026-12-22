"""World Model 学習（段階2項目1）の検査（標準ライブラリの unittest と torch）。

実行: python3 -m unittest tests/world_model_learning_test.py -v
形状・データ検査の拒否・unroll長の不一致・学習で損失が下がること・保存と読込の往復・デバイス選択を検査する。
学習の煙試験は、テスト内で作る小さな合成データを使う（Core 盤面のデータは #217 の完了後に入る）。
"""

import json
import math
import random
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
LEARNING_DIR = REPO / "tools" / "world_model_planning" / "learning"
sys.path.insert(0, str(LEARNING_DIR))
sys.path.insert(0, str(REPO / "tools"))

import torch  # noqa: E402

from checkpoint import load_checkpoint, save_checkpoint  # noqa: E402
from dataset import load_windows, windows_from_records  # noqa: E402
from learning_core.device import resolve_device  # noqa: E402
from trainer import TrainConfig, train, unroll_loss  # noqa: E402
from world_model import WorldModel, WorldModelSpec  # noqa: E402

OBS_DIM = 6
ACTION_DIM = 4
UNROLL = 3


# {
#   "責務": {"make_records": "固定 seed で、学習可能な規則を持つ合成の窓を作る"},
#   "処理": ["1: 観測を乱数で作る", "2: 方策の教師を観測の線形和の softmax にする", "3: 価値と報酬も観測と着手から決まる値にする"],
#   "引数": {"count": "窓の数", "unroll": "窓の K"},
#   "戻り値": {"records": "JSON と同じ形の辞書の列"}
# }
def make_records(count: int, unroll: int) -> list:
    rng = random.Random(1)
    weights = [[rng.uniform(-1, 1) for _ in range(OBS_DIM)] for _ in range(ACTION_DIM)]
    records = []
    for _ in range(count):
        obs = [rng.uniform(-1, 1) for _ in range(OBS_DIM)]
        actions = [rng.randrange(ACTION_DIM) for _ in range(unroll)]
        policy = []
        value = []
        for step in range(unroll + 1):
            scores = [sum(w * o for w, o in zip(row, obs)) for row in weights]
            exps = [math.exp(s) for s in scores]
            total = sum(exps)
            policy.append([e / total for e in exps])
            value.append(math.tanh(obs[0] + 0.1 * step))
        rewards = [0.5 * obs[action % OBS_DIM] for action in actions]
        records.append({"obs": obs, "actions": actions, "rewards": rewards, "policy": policy, "value": value})
    return records


class WorldModelSpecTest(unittest.TestCase):
    # {
    #   "責務": {"test_rejects_non_positive_dimension": "1未満の次元を拒否する"},
    #   "処理": ["0 の次元で ValueError になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_rejects_non_positive_dimension(self):
        with self.assertRaises(ValueError):
            WorldModelSpec(obs_dim=0, action_dim=4)
        with self.assertRaises(ValueError):
            WorldModelSpec(obs_dim=6, action_dim=4, latent_dim=True)

    # {
    #   "責務": {"test_shapes": "representation・dynamics・prediction の形状を確かめる"},
    #   "処理": ["バッチ2で各部品を通し、形状と値域を見る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_shapes(self):
        spec = WorldModelSpec(obs_dim=OBS_DIM, action_dim=ACTION_DIM, latent_dim=8, hidden=16)
        model = WorldModel(spec)
        obs = torch.randn(2, OBS_DIM)
        latent = model.represent(obs)
        self.assertEqual(tuple(latent.shape), (2, 8))
        self.assertTrue(bool((latent.abs() <= 1.0).all()))
        next_latent, reward = model.dynamics(latent, torch.tensor([0, 3]))
        self.assertEqual(tuple(next_latent.shape), (2, 8))
        self.assertEqual(tuple(reward.shape), (2,))
        logits, value = model.predict(next_latent)
        self.assertEqual(tuple(logits.shape), (2, ACTION_DIM))
        self.assertEqual(tuple(value.shape), (2,))
        self.assertTrue(bool((value.abs() <= 1.0).all()))


class DatasetTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "検査用の仕様と正しい窓の列を用意する"},
    #   "処理": ["仕様と合成の窓を作る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def setUp(self):
        self.spec = WorldModelSpec(obs_dim=OBS_DIM, action_dim=ACTION_DIM, latent_dim=8, hidden=16)
        self.records = make_records(5, UNROLL)

    # {
    #   "責務": {"test_loads_valid_lines": "正しい JSON Lines を読めることを確かめる"},
    #   "処理": ["一時ファイルに書いて読み、窓数と K を見る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_loads_valid_lines(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "windows.jsonl"
            path.write_text("\n".join(json.dumps(r) for r in self.records) + "\n", encoding="utf-8")
            windows = load_windows(str(path), self.spec, UNROLL)
        self.assertEqual(len(windows), 5)
        self.assertEqual(tuple(windows.policy.shape), (5, UNROLL + 1, ACTION_DIM))

    # {
    #   "責務": {"test_rejects_bad_records": "形式に合わない窓を行番号つきで拒否する"},
    #   "処理": ["着手の範囲外、方策の和の誤り、価値の範囲外、unroll長違い、JSON でない行を順に拒否する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_rejects_bad_records(self):
        base = self.records[0]
        bad_cases = {
            "action_out_of_range": dict(base, actions=[0, 1, ACTION_DIM]),
            "policy_sum": dict(base, policy=[[0.5, 0.5, 0.5, 0.0]] * (UNROLL + 1)),
            "value_range": dict(base, value=[2.0] * (UNROLL + 1)),
            "wrong_unroll": dict(base, actions=[0, 1], rewards=[0.0, 0.0]),
            "nan_obs": dict(base, obs=[float("nan")] + base["obs"][1:]),
            "missing_key": {k: v for k, v in base.items() if k != "value"},
        }
        for name, record in bad_cases.items():
            with self.subTest(name=name):
                with self.assertRaises(ValueError):
                    windows_from_records([record], self.spec, UNROLL)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.jsonl"
            path.write_text(json.dumps(base) + "\n{not json}\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "2 行目"):
                load_windows(str(path), self.spec, UNROLL)

    # {
    #   "責務": {"test_rejects_empty": "窓が無い入力を拒否する"},
    #   "処理": ["空の列で ValueError になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_rejects_empty(self):
        with self.assertRaises(ValueError):
            windows_from_records([], self.spec, UNROLL)


class TrainerTest(unittest.TestCase):
    # {
    #   "責務": {"test_training_reduces_loss": "合成データで学習すると損失が下がることを確かめる"},
    #   "処理": ["固定 seed で窓を作り、数エポック学習して、最初と最後の合計損失を比べる", "損失は有限であることも見る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_training_reduces_loss(self):
        spec = WorldModelSpec(obs_dim=OBS_DIM, action_dim=ACTION_DIM, latent_dim=8, hidden=32)
        windows = windows_from_records(make_records(64, UNROLL), spec, UNROLL)
        config = TrainConfig(unroll=UNROLL, epochs=30, batch_size=16, learning_rate=3e-3, seed=0)
        model = WorldModel(spec)
        history = train(model, windows, config, torch.device("cpu"))
        self.assertEqual(len(history), 30)
        for entry in history:
            self.assertTrue(all(math.isfinite(v) for v in entry.values()))
        self.assertLess(history[-1]["total"], history[0]["total"] * 0.8)

    # {
    #   "責務": {"test_rejects_unroll_mismatch": "窓の K と設定の K が違う学習を拒否する"},
    #   "処理": ["K=3 の窓を K=2 の設定で学習して ValueError になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_rejects_unroll_mismatch(self):
        spec = WorldModelSpec(obs_dim=OBS_DIM, action_dim=ACTION_DIM, latent_dim=8, hidden=16)
        windows = windows_from_records(make_records(4, UNROLL), spec, UNROLL)
        with self.assertRaises(ValueError):
            train(WorldModel(spec), windows, TrainConfig(unroll=2, epochs=1), torch.device("cpu"))

    # {
    #   "責務": {"test_config_rejects_invalid_values": "範囲外の学習設定を拒否する"},
    #   "処理": ["0 の epochs、負の学習率、無限大の学習率で ValueError になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_config_rejects_invalid_values(self):
        with self.assertRaises(ValueError):
            TrainConfig(epochs=0)
        with self.assertRaises(ValueError):
            TrainConfig(learning_rate=-1.0)
        with self.assertRaises(ValueError):
            TrainConfig(learning_rate=float("inf"))

    # {
    #   "責務": {"test_unroll_loss_parts_are_finite": "unroll損失の各項が有限で、合計が各項の和になることを確かめる"},
    #   "処理": ["1窓で損失を計算し、total と各項の和を比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_unroll_loss_parts_are_finite(self):
        spec = WorldModelSpec(obs_dim=OBS_DIM, action_dim=ACTION_DIM, latent_dim=8, hidden=16)
        windows = windows_from_records(make_records(2, UNROLL), spec, UNROLL)
        parts = unroll_loss(WorldModel(spec), windows)
        for value in parts.values():
            self.assertTrue(bool(torch.isfinite(value)))
        total = parts["total"].detach()
        parts_sum = (parts["policy"] + parts["value"] + parts["reward"]).detach()
        self.assertAlmostEqual(float(total), float(parts_sum), places=5)


class CheckpointTest(unittest.TestCase):
    # {
    #   "責務": {"test_round_trip": "保存して読み込んだモデルの出力が元と同じことを確かめる"},
    #   "処理": ["モデルを保存し、読み直して同じ観測で出力を比べる", "形式が違うファイルを拒否することも見る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_round_trip(self):
        spec = WorldModelSpec(obs_dim=OBS_DIM, action_dim=ACTION_DIM, latent_dim=8, hidden=16)
        torch.manual_seed(3)
        model = WorldModel(spec).eval()
        obs = torch.randn(3, OBS_DIM)
        with tempfile.TemporaryDirectory() as tmp:
            path = str(Path(tmp) / "model.pt")
            save_checkpoint(path, model)
            loaded = load_checkpoint(path, torch.device("cpu"))
            torch.save({"format": "other"}, str(Path(tmp) / "other.pt"))
            with self.assertRaises(ValueError):
                load_checkpoint(str(Path(tmp) / "other.pt"), torch.device("cpu"))
        self.assertEqual(loaded.spec, spec)
        with torch.no_grad():
            before = model(obs)
            after = loaded(obs)
        self.assertTrue(torch.allclose(before[0], after[0]))
        self.assertTrue(torch.allclose(before[1], after[1]))


class DeviceTest(unittest.TestCase):
    # {
    #   "責務": {"test_cpu_request_and_auto_fallback": "cpu 指定と auto の CPU への落ち方を確かめる"},
    #   "処理": ["cpu 指定は CPU を返す", "gpu 指定で CUDA が無い環境なら CPU に落ち、理由が残る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_cpu_request_and_auto_fallback(self):
        cpu = resolve_device("cpu", environ={})
        self.assertEqual(cpu.name, "cpu")
        if not torch.cuda.is_available():
            gpu = resolve_device("gpu", environ={})
            self.assertEqual(gpu.name, "cpu")
            self.assertNotEqual(gpu.fallback_reason, "")


if __name__ == "__main__":
    unittest.main()
