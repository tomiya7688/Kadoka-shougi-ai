"""tools/learning_core の unittest（デバイス・資源上限・塊読み・勾配・再開・段階学習）。"""

from __future__ import annotations

import os
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

try:
    import torch
except ImportError:  # torch 未導入の環境では torch を使う検査だけを飛ばす。導入は install_backend.sh（Issue #428）
    torch = None

from learning_core import budget, curriculum, dataset_stream  # noqa: E402

if torch is not None:
    from learning_core import device, models, trainer  # noqa: E402

NEEDS_TORCH = unittest.skipIf(torch is None, "torch が未導入（Issue #428: install_backend.sh で導入）")
SHAPE = (3, 4, 4)
IN_DIM = 3 * 4 * 4
POLICY_DIM = 5
SPEC = None if torch is None else models.ModelSpec("residual_mlp", SHAPE, POLICY_DIM, width=4, depth=1)


# {
#   "責務": {"make_shard": "乱数で小さな学習データのシャードを書く"},
#   "処理": ["seed から x・pi（総和 1）・v を作る", "write_shard で保存する"],
#   "引数": {"path": "保存先", "rows": "行数", "seed": "乱数 seed"},
#   "戻り値": {"path": "書いたパス"}
# }
def make_shard(path: Path, rows: int, seed: int) -> Path:
    rng = np.random.default_rng(seed)
    x = rng.normal(size=(rows, IN_DIM))
    pi = rng.random((rows, POLICY_DIM))
    pi /= pi.sum(axis=1, keepdims=True)
    v = np.tanh(x[:, 0])
    return dataset_stream.write_shard(path, x, pi, v)


# {
#   "責務": {"DeviceTest": "デバイス選択の規則を検査する"}
# }
@NEEDS_TORCH
class DeviceTest(unittest.TestCase):
    # {"責務": {"_fake": "cuda の有無を差し替えた偽の torch を返す"}, "処理": ["本物の torch を包み cuda.is_available だけ差し替える"], "引数": {"cuda": "cuda が使えるか"}, "戻り値": {"loader": "torch を返す関数"}}
    def _fake(self, cuda: bool):
        class Cuda:
            @staticmethod
            def is_available():
                return cuda

        class Fake:
            def __getattr__(self, name):
                return getattr(torch, name)

            cuda = Cuda()

        return lambda: Fake()

    # {"責務": {"test_cpu": "cpu 指定は cuda があっても cpu"}, "処理": ["resolve_device を呼ぶ"], "引数": {}, "戻り値": []}
    def test_cpu(self) -> None:
        d = device.resolve_device("cpu", environ={}, torch_loader=self._fake(True))
        self.assertEqual(d.name, "cpu")

    # {"責務": {"test_auto_falls_back": "cuda が無ければ auto と gpu は cpu に落ち理由を残す"}, "処理": ["cuda 無しの偽 torch を渡す"], "引数": {}, "戻り値": []}
    def test_auto_falls_back(self) -> None:
        for req in ("auto", "gpu"):
            d = device.resolve_device(req, environ={}, torch_loader=self._fake(False))
            self.assertEqual(d.name, "cpu")
            self.assertTrue(d.fallback_reason)

    # {"責務": {"test_gpu_when_available": "cuda があれば auto と gpu は gpu"}, "処理": ["cuda 有りの偽 torch を渡す"], "引数": {}, "戻り値": []}
    def test_gpu_when_available(self) -> None:
        for req in ("auto", "gpu"):
            d = device.resolve_device(req, environ={}, torch_loader=self._fake(True))
            self.assertEqual((d.name, d.torch_device.type), ("gpu", "cuda"))

    # {"責務": {"test_env_and_invalid": "環境変数で選べ、不正値は拒否する"}, "処理": ["環境変数を渡す", "不正値を渡す"], "引数": {}, "戻り値": []}
    def test_env_and_invalid(self) -> None:
        d = device.resolve_device(None, environ={"KADOKA_DEVICE": "cpu"})
        self.assertEqual(d.requested, "cpu")
        with self.assertRaises(ValueError):
            device.resolve_device("tpu", environ={})


# {
#   "責務": {"BudgetTest": "資源上限の適用と分割を検査する"}
# }
class BudgetTest(unittest.TestCase):
    # {"責務": {"test_apply": "環境変数と作業ディレクトリへ上限が反映される"}, "処理": ["apply_budget を辞書へ適用する"], "引数": {}, "戻り値": []}
    def test_apply(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            b = budget.ResourceBudget(2, 512, Path(tmp) / "w")
            env: dict = {}
            budget.apply_budget(b, environ=env)
            for name in budget.THREAD_ENV_NAMES:
                self.assertEqual(env[name], "2")
            self.assertEqual(env[budget.MEMORY_ENV], "512")
            self.assertTrue((Path(tmp) / "w").is_dir())

    # {"責務": {"test_from_environ_and_chunk": "環境変数から作り、塊の行数が上限に収まる"}, "処理": ["budget_from_environ", "max_chunk_rows"], "引数": {}, "戻り値": []}
    def test_from_environ_and_chunk(self) -> None:
        b = budget.budget_from_environ({"KADOKA_LEARN_THREADS": "3", "KADOKA_MEMORY_LIMIT_MB": "4"})
        self.assertEqual((b.threads, b.memory_limit_mb), (3, 4))
        rows = b.max_chunk_rows(1000)
        self.assertLessEqual(rows * 1000, 4 * 1024 * 1024 * budget.CHUNK_MEMORY_SHARE)
        self.assertGreaterEqual(b.max_chunk_rows(10**12), 1)

    # {"責務": {"test_split": "担当分割が全体を超えると拒否する"}, "処理": ["split_budget を 2 回呼ぶ"], "引数": {}, "戻り値": []}
    def test_split(self) -> None:
        parts = budget.split_budget(4, 1000, {"train": (2, 0.5), "match": (1, 0.3), "dev": (1, 0.2)}, Path("w"))
        self.assertEqual(parts["train"].memory_limit_mb, 500)
        with self.assertRaises(ValueError):
            budget.split_budget(4, 1000, {"a": (3, 0.5), "b": (2, 0.3)}, Path("w"))

    # {"責務": {"test_invalid": "1 未満の値を拒否する"}, "処理": ["ResourceBudget を作る"], "引数": {}, "戻り値": []}
    def test_invalid(self) -> None:
        with self.assertRaises(ValueError):
            budget.ResourceBudget(0, 10, Path("w"))


# {
#   "責務": {"DatasetStreamTest": "塊読みを検査する"}
# }
class DatasetStreamTest(unittest.TestCase):
    # {"責務": {"test_chunks": "塊の行数上限・総行数・出所・再現性を確かめる"}, "処理": ["2 シャードを作り読む"], "引数": {}, "戻り値": []}
    def test_chunks(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            make_shard(Path(tmp) / "a.npz", 25, 1)
            make_shard(Path(tmp) / "b.npz", 10, 2)
            s = dataset_stream.ShardSet.from_directory(Path(tmp), dataset_stream.SOURCE_LIGHT)
            chunks = list(s.iter_chunks(10))
            self.assertEqual([c.rows() for c in chunks], [10, 10, 5, 10])
            self.assertEqual(s.count_rows(), 35)
            self.assertTrue(all(c.source == "light_league" for c in chunks))
            a = [c.x.sum() for c in s.iter_chunks(10, seed=[1])]
            b = [c.x.sum() for c in s.iter_chunks(10, seed=[1])]
            self.assertEqual(a, b)
            self.assertEqual(sum(c.rows() for c in s.iter_chunks(10, seed=[1], keep_ratio=0.5)), 5 + 5 + 3 + 5)

    # {"責務": {"test_invalid_source": "未知の出所を拒否する"}, "処理": ["ShardSet を作る"], "引数": {}, "戻り値": []}
    def test_invalid_source(self) -> None:
        with self.assertRaises(ValueError):
            dataset_stream.ShardSet([], "other")


# {
#   "責務": {"ModelTest": "各モデルの形・勾配・未知の種類を検査する"}
# }
@NEEDS_TORCH
class ModelTest(unittest.TestCase):
    # {"責務": {"test_shapes": "全種類で方策と価値の形が正しい"}, "処理": ["各 kind を作り順伝播する"], "引数": {}, "戻り値": []}
    def test_shapes(self) -> None:
        for kind in models.KINDS:
            spec = models.ModelSpec(kind, SHAPE, POLICY_DIM, width=8, depth=2, heads=2)
            logits, value = models.build_model(spec).eval()(torch.zeros(3, IN_DIM))
            self.assertEqual(tuple(logits.shape), (3, POLICY_DIM), kind)
            self.assertEqual(tuple(value.shape), (3,), kind)

    # {"責務": {"test_unknown_kind": "未知の種類と割り切れない heads を拒否する"}, "処理": ["build_model を呼ぶ"], "引数": {}, "戻り値": []}
    def test_unknown_kind(self) -> None:
        with self.assertRaises(ValueError):
            models.build_model(models.ModelSpec("nnue", SHAPE, POLICY_DIM))
        with self.assertRaises(ValueError):
            models.build_model(models.ModelSpec("transformer", SHAPE, POLICY_DIM, width=10, heads=4))

    # {"責務": {"test_gradient_check": "損失の勾配が有限差分と一致する（float64・BN の無い種類）"}, "処理": ["float64 で数点の重みを動かして比べる"], "引数": {}, "戻り値": []}
    def test_gradient_check(self) -> None:
        torch.manual_seed(0)
        model = models.build_model(models.ModelSpec("residual_mlp", SHAPE, POLICY_DIM, width=4, depth=1)).double()
        x = torch.randn(4, IN_DIM, dtype=torch.double)
        pi = torch.softmax(torch.randn(4, POLICY_DIM, dtype=torch.double), dim=1)
        v = torch.tanh(torch.randn(4, dtype=torch.double))

        def loss_fn():
            logits, value = model(x)
            return -(pi * torch.log_softmax(logits, 1)).sum(1).mean() + ((value - v) ** 2).mean()

        model.zero_grad()
        loss_fn().backward()
        eps = 1e-6
        for name, p in model.named_parameters():
            flat, grad = p.data.view(-1), p.grad.view(-1)
            for k in range(0, flat.numel(), max(1, flat.numel() // 3)):
                old = flat[k].item()
                flat[k] = old + eps
                up = loss_fn().item()
                flat[k] = old - eps
                down = loss_fn().item()
                flat[k] = old
                self.assertAlmostEqual((up - down) / (2 * eps), grad[k].item(), places=6, msg=name)


# {
#   "責務": {"TrainerTest": "学習の再開・段階学習の順序を検査する"}
# }
@NEEDS_TORCH
class TrainerTest(unittest.TestCase):
    # {"責務": {"_setup": "軽量・公式のシャードと計画を作る"}, "処理": ["各 2 シャードを書く", "2 段階計画を作る"], "引数": {"root": "作業ディレクトリ"}, "戻り値": {"stages": "計画"}}
    def _setup(self, root: Path) -> list:
        light = [make_shard(root / "light" / f"l{i}.npz", 30, 10 + i) for i in range(2)]
        official = [make_shard(root / "official" / f"o{i}.npz", 20, 20 + i) for i in range(2)]
        return curriculum.build_two_stage_plan(
            dataset_stream.ShardSet(light, dataset_stream.SOURCE_LIGHT),
            dataset_stream.ShardSet(official, dataset_stream.SOURCE_OFFICIAL),
            light_epochs=2, official_epochs=2, light_replay_ratio=0.5,
        )

    # {"責務": {"test_resume_matches": "途中で止めて再開した結果が一括実行と一致する"}, "処理": ["一括実行", "3 エポックで止めて再開", "ハッシュと履歴を比べる"], "引数": {}, "戻り値": []}
    def test_resume_matches(self) -> None:
        cfg = trainer.TrainConfig(SPEC, seed=5, batch_size=7, chunk_rows=16)
        cpu = device.resolve_device("cpu", environ={})
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            stages = self._setup(root)
            full = trainer.train(cfg, stages, cpu, root / "ck_full")
            part = trainer.train(cfg, stages, cpu, root / "ck_part", max_epochs_this_run=3)
            self.assertFalse(part["completed"])
            resumed = trainer.train(cfg, stages, cpu, root / "ck_part")
            self.assertTrue(resumed["completed"])
            self.assertEqual(resumed["resumed_from_epoch"], 3)
            self.assertEqual(full["params_sha256"], resumed["params_sha256"])
            self.assertEqual(full["history"], resumed["history"])

    # {"責務": {"test_stage_order": "軽量が先、公式が後で、公式段階に軽量の再提示が混ざる"}, "処理": ["履歴の出所別行数を見る"], "引数": {}, "戻り値": []}
    def test_stage_order(self) -> None:
        cfg = trainer.TrainConfig(SPEC, seed=5, chunk_rows=16)
        with tempfile.TemporaryDirectory() as tmp:
            stages = self._setup(Path(tmp))
            result = trainer.train(cfg, stages, device.resolve_device("cpu", environ={}))
            self.assertEqual([h["stage"] for h in result["history"]], ["light", "light", "official", "official"])
            for h in result["history"][:2]:
                self.assertEqual(h["rows_by_source"], {"light_league": 60, "official_league": 0})
            for h in result["history"][2:]:
                self.assertEqual(h["rows_by_source"]["official_league"], 40)
                self.assertGreater(h["rows_by_source"]["light_league"], 0)
                self.assertLess(h["rows_by_source"]["light_league"], 60)

    # {"責務": {"test_loss_decreases": "同じデータを繰り返すと損失が下がる"}, "処理": ["公式データのみ 6 エポック学習する"], "引数": {}, "戻り値": []}
    def test_loss_decreases(self) -> None:
        cfg = trainer.TrainConfig(SPEC, seed=1, lr=1e-2, batch_size=10, chunk_rows=64)
        with tempfile.TemporaryDirectory() as tmp:
            p = make_shard(Path(tmp) / "o.npz", 40, 3)
            off = dataset_stream.ShardSet([p], dataset_stream.SOURCE_OFFICIAL)
            empty = dataset_stream.ShardSet([], dataset_stream.SOURCE_LIGHT)
            plan = curriculum.build_two_stage_plan(empty, off, 0, 6, 0.0)
            result = trainer.train(cfg, plan, device.resolve_device("cpu", environ={}))
            losses = [h["mean_loss"] for h in result["history"]]
            self.assertLess(losses[-1], losses[0])

    # {"責務": {"test_plan_edges": "データが無い・割合 0・範囲外を扱う"}, "処理": ["build_two_stage_plan を呼ぶ"], "引数": {}, "戻り値": []}
    def test_plan_edges(self) -> None:
        empty = dataset_stream.ShardSet([], dataset_stream.SOURCE_LIGHT)
        off_empty = dataset_stream.ShardSet([], dataset_stream.SOURCE_OFFICIAL)
        with self.assertRaises(ValueError):
            curriculum.build_two_stage_plan(empty, off_empty, 1, 1, 0.5)
        with tempfile.TemporaryDirectory() as tmp:
            p = make_shard(Path(tmp) / "o.npz", 5, 1)
            off = dataset_stream.ShardSet([p], dataset_stream.SOURCE_OFFICIAL)
            plan = curriculum.build_two_stage_plan(empty, off, 1, 1, 0.5)
            self.assertEqual([s.name for s in plan], ["official"])
            with self.assertRaises(ValueError):
                curriculum.build_two_stage_plan(empty, off, 1, 1, 1.5)

    # {"責務": {"test_mismatch_and_budget": "設定が違うチェックポイントを拒否し、上限で塊が縮む"}, "処理": ["別 seed で再開を試す", "budget 付きで実行"], "引数": {}, "戻り値": []}
    def test_mismatch_and_budget(self) -> None:
        cpu = device.resolve_device("cpu", environ={})
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            stages = self._setup(root)
            cfg = trainer.TrainConfig(SPEC, seed=5, chunk_rows=16)
            trainer.train(cfg, stages, cpu, root / "ck", max_epochs_this_run=1)
            other = trainer.TrainConfig(SPEC, seed=6, chunk_rows=16)
            with self.assertRaises(ValueError):
                trainer.train(other, stages, cpu, root / "ck")
            small = budget.ResourceBudget(1, 1, root / "w")
            res = trainer.train(cfg, stages, cpu, None, small, max_epochs_this_run=1)
            self.assertLessEqual(res["config"]["chunk_rows_effective"], 16)

    # {"責務": {"test_cli": "CLI が結果 JSON を書く"}, "処理": ["小さなデータで main を呼ぶ"], "引数": {}, "戻り値": []}
    def test_cli(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            self._setup(root)
            saved = dict(os.environ)
            try:
                code = trainer.main([
                    "--light-dir", str(root / "light"), "--official-dir", str(root / "official"),
                    "--kind", "residual_mlp", "--in-shape", "3", "4", "4", "--policy-dim", str(POLICY_DIM),
                    "--width", "4", "--depth", "1",
                    "--seed", "1", "--light-epochs", "1", "--official-epochs", "1",
                    "--light-replay-ratio", "0.5", "--device", "cpu", "--work-dir", str(root / "w"),
                    "--result", str(root / "r.json"),
                ])
            finally:
                os.environ.clear()
                os.environ.update(saved)
            self.assertEqual(code, 0)
            self.assertIn("params_sha256", (root / "r.json").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
