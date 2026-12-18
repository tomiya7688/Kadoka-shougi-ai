"""GPU の経路を GPU なしで検証する unittest（meta デバイス・CUDA 判定の差し替え・CPU の bf16 autocast）。
実 CUDA 上の数値は CudaUnverifiedTest にまとめ、GPU がある時だけ走らせる（Issue #428）。
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

try:
    import torch
    from torch.utils._python_dispatch import TorchDispatchMode
except ImportError:  # torch 未導入の環境では全検査を飛ばす。導入は install_backend.sh（Issue #428）
    torch = None
    TorchDispatchMode = object

if torch is not None:
    from learning_core import curriculum, dataset_stream, device, models, trainer  # noqa: E402

NEEDS_TORCH = unittest.skipIf(torch is None, "torch が未導入（Issue #428: install_backend.sh で導入）")
SHAPE = (3, 4, 4)
IN_DIM = 3 * 4 * 4
POLICY_DIM = 5
KINDS = ("resnet", "transformer", "residual_mlp")


# {
#   "責務": {"_spec": "検査用の小さなモデル仕様を返す"},
#   "処理": ["種類ごとに幅・深さを小さくした ModelSpec を作る"],
#   "引数": {"kind": "モデルの種類"},
#   "戻り値": {"spec": "ModelSpec"}
# }
def _spec(kind: str):
    return models.ModelSpec(kind, SHAPE, POLICY_DIM, width=8, depth=1, heads=2)


# {
#   "責務": {"_make_plan": "小さな乱数シャードから 1 エポックの計画を作る"},
#   "処理": ["x・pi・v を seed から作って保存する", "公式のみ 1 エポックの計画にする"],
#   "引数": {"root": "作業ディレクトリ"},
#   "戻り値": {"plan": "段階計画"}
# }
def _make_plan(root: Path) -> list:
    rng = np.random.default_rng(3)
    x = rng.normal(size=(12, IN_DIM))
    pi = rng.random((12, POLICY_DIM))
    pi /= pi.sum(axis=1, keepdims=True)
    path = dataset_stream.write_shard(root / "o.npz", x, pi, np.tanh(x[:, 0]))
    off = dataset_stream.ShardSet([path], dataset_stream.SOURCE_OFFICIAL)
    empty = dataset_stream.ShardSet([], dataset_stream.SOURCE_LIGHT)
    return curriculum.build_two_stage_plan(empty, off, 0, 1, 0.0)


# {
#   "責務": {"_DeviceRecorder": "実行された全演算のテンソルのデバイスを記録する"},
#   "フィールド": {"armed": "真になるまでは記録しない（モデルの初期化は cpu で行うため）", "seen": "(演算名, デバイス種別) の集合", "ops": "演算の数", "cpu_arrays": "cpu 上の 0 次元でないテンソルが現れた演算名の集合"}
# }
class _DeviceRecorder(TorchDispatchMode):
    # {"責務": {"__init__": "記録を空にする"}, "処理": ["集合と数を初期化する"], "引数": {}, "戻り値": []}
    def __init__(self) -> None:
        super().__init__()
        self.seen = set()
        self.cpu_arrays = set()
        self.ops = 0
        self.armed = False

    # {
    #   "責務": {"__torch_dispatch__": "演算の入出力のデバイスを記録して実行する"},
    #   "処理": ["引数のテンソルのデバイスを集める", "演算を実行し出力のデバイスも集める"],
    #   "引数": {"func": "演算", "types": "型", "args": "位置引数", "kwargs": "キーワード引数"},
    #   "戻り値": {"out": "演算の結果"}
    # }
    def __torch_dispatch__(self, func, types, args=(), kwargs=None):
        kwargs = kwargs or {}
        if not self.armed:
            return func(*args, **kwargs)
        self.ops += 1
        for item in torch.utils._pytree.tree_leaves((args, kwargs)):
            if isinstance(item, torch.Tensor):
                self.seen.add((str(func), item.device.type))
                if item.device.type == "cpu" and item.dim() > 0:
                    self.cpu_arrays.add(str(func))
        out = func(*args, **kwargs)
        for item in torch.utils._pytree.tree_leaves(out):
            if isinstance(item, torch.Tensor):
                self.seen.add((str(func), item.device.type))
        return out


# {
#   "責務": {"MetaPlacementTest": "meta デバイスで学習 1 ステップを流し、全計算の配置を形と型だけで検査する"}
# }
@NEEDS_TORCH
class MetaPlacementTest(unittest.TestCase):
    # {
    #   "責務": {"_meta_device": "torch_device が meta の Device を作る"},
    #   "処理": ["Device を cpu 名のまま torch_device だけ meta にする"],
    #   "引数": {},
    #   "戻り値": {"device": "Device"}
    # }
    def _meta_device(self):
        return device.Device("cpu", "cpu", torch, torch.device("meta"))

    # {
    #   "責務": {"test_models_on_meta": "全モデルの全パラメータ・バッファが meta に載り、順伝播と逆伝播も meta で出る"},
    #   "処理": ["meta へ移したモデルを順伝播・逆伝播する", "パラメータ・勾配・出力のデバイスと形を検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_models_on_meta(self) -> None:
        for kind in KINDS:
            with self.subTest(kind=kind):
                model = models.build_model(_spec(kind)).to(torch.device("meta"))
                for tensor in list(model.parameters()) + list(model.buffers()):
                    self.assertEqual(tensor.device.type, "meta")
                x = torch.empty(6, IN_DIM, device="meta")
                logits, value = model(x)
                self.assertEqual(logits.device.type, "meta")
                self.assertEqual(tuple(logits.shape), (6, POLICY_DIM))
                self.assertEqual(tuple(value.shape), (6,))
                self.assertEqual(logits.dtype, torch.float32)
                (logits.sum() + value.sum()).backward()
                for p in model.parameters():
                    self.assertEqual(p.grad.device.type, "meta")
                    self.assertEqual(p.grad.shape, p.shape)

    # {
    #   "責務": {"test_train_step_on_meta": "trainer.train を meta で実際に流し、計算がすべて meta で行われる"},
    #   "処理": [
    #     "meta 上で値を読む float 化とダイジェストだけ差し替える",
    #     "演算の記録器の下で train を 1 エポック流す",
    #     "cpu 上の演算が、入力の cpu から meta への複製だけであることを確かめる"
    #   ],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_train_step_on_meta(self) -> None:
        for kind in KINDS:
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as tmp:
                plan = _make_plan(Path(tmp))
                cfg = trainer.TrainConfig(_spec(kind), seed=1, batch_size=5, chunk_rows=12)
                recorder = _DeviceRecorder()
                real_autocast = torch.autocast
                autocast_types = []

                def spy(*args, **kwargs):
                    # meta は autocast 非対応のため、要求されたデバイス種別だけ記録して無効の cpu autocast に替える
                    autocast_types.append(kwargs.get("device_type"))
                    recorder.armed = True  # 最初の順伝播から記録を始める
                    return real_autocast(device_type="cpu", dtype=torch.bfloat16, enabled=False)

                with mock.patch.object(torch.Tensor, "__float__", lambda self: 0.0), mock.patch.object(
                    trainer, "params_digest", lambda model: "meta"
                ), mock.patch.object(torch, "autocast", spy):
                    with recorder:
                        result = trainer.train(cfg, plan, self._meta_device())
                self.assertTrue(result["completed"])
                self.assertEqual(set(autocast_types), {"meta"})
                self.assertGreater(recorder.ops, 50)
                self.assertIn("meta", {d for _, d in recorder.seen})
                # cpu に現れてよいのは入力を meta へ複製・持ち上げる演算と、optimizer の 0 次元の step カウンタだけ
                self.assertEqual({n for n in recorder.cpu_arrays if "_to_copy" not in n and "lift_fresh" not in n}, set())


# {
#   "責務": {"CudaSelectionTest": "CUDA 判定を差し替え、auto が cuda になる経路を実 CUDA なしで検査する"}
# }
@NEEDS_TORCH
class CudaSelectionTest(unittest.TestCase):
    # {
    #   "責務": {"test_auto_selects_cuda": "is_available が真なら auto と gpu が cuda・gpu 名・理由なしになる"},
    #   "処理": ["is_available と device_count を差し替える", "resolve_device の結果を検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_auto_selects_cuda(self) -> None:
        with mock.patch.object(torch.cuda, "is_available", return_value=True), mock.patch.object(
            torch.cuda, "device_count", return_value=1
        ):
            for req in ("auto", "gpu"):
                d = device.resolve_device(req, environ={})
                self.assertEqual(d.name, "gpu")
                self.assertEqual(d.torch_device.type, "cuda")
                self.assertEqual(d.fallback_reason, "")
            self.assertEqual(device.resolve_device("cpu", environ={}).name, "cpu")

    # {
    #   "責務": {"test_describe_uses_gpu_name": "gpu 選択時の describe が GPU 名を問い合わせる"},
    #   "処理": ["get_device_name を差し替えて describe を呼ぶ"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_describe_uses_gpu_name(self) -> None:
        with mock.patch.object(torch.cuda, "is_available", return_value=True), mock.patch.object(
            torch.cuda, "get_device_name", return_value="偽GPU"
        ):
            record = device.resolve_device("auto", environ={}).describe()
        self.assertEqual(record["name"], "gpu")
        self.assertEqual(record["gpu_name"], "偽GPU")

    # {
    #   "責務": {"test_fallback_reason": "cuda が無ければ auto と gpu が cpu に落ち理由を残す"},
    #   "処理": ["is_available を偽にして選択する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_fallback_reason(self) -> None:
        with mock.patch.object(torch.cuda, "is_available", return_value=False), mock.patch.object(
            torch.cuda, "device_count", return_value=0
        ):
            for req in ("auto", "gpu"):
                d = device.resolve_device(req, environ={})
                self.assertEqual(d.name, "cpu")
                self.assertNotEqual(d.fallback_reason, "")

    # {
    #   "責務": {"test_bf16_enabled_only_on_gpu_name": "bf16 は gpu 名かつ amp 真の時だけ有効になる"},
    #   "処理": ["torch.autocast を記録用に包んで train を流し、enabled を集める"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_bf16_enabled_only_on_gpu_name(self) -> None:
        flags = {}
        real = torch.autocast
        for name, amp in (("gpu", True), ("gpu", False), ("cpu", True)):
            seen = []

            def spy(*args, _seen=seen, **kwargs):
                _seen.append(kwargs.get("enabled"))
                kwargs["enabled"] = False  # 実 CUDA の autocast は呼ばない
                kwargs["device_type"] = "cpu"
                return real(*args, **kwargs)

            fake = device.Device("auto", name, torch, torch.device("cpu"))
            with tempfile.TemporaryDirectory() as tmp, mock.patch.object(torch, "autocast", spy), mock.patch.object(
                torch.cuda, "get_device_name", return_value="偽GPU"
            ):
                cfg = trainer.TrainConfig(_spec("residual_mlp"), seed=1, batch_size=6, chunk_rows=12, amp=amp)
                trainer.train(cfg, _make_plan(Path(tmp)), fake)
            flags[(name, amp)] = set(seen)
        self.assertEqual(flags[("gpu", True)], {True})
        self.assertEqual(flags[("gpu", False)], {False})
        self.assertEqual(flags[("cpu", True)], {False})


# {
#   "責務": {"Bf16PathTest": "bf16 の分岐を CPU の autocast で実行し、有限性と float32 との一致を検査する"}
# }
@NEEDS_TORCH
class Bf16PathTest(unittest.TestCase):
    # {
    #   "責務": {"_run": "同じ seed・重み・入力で 1 回の損失計算と逆伝播を行う"},
    #   "処理": ["seed を固定してモデルを作る", "trainer と同じ式で損失を出す", "bf16 なら CPU の autocast で順伝播する"],
    #   "引数": {"kind": "モデルの種類", "bf16": "autocast を使うか"},
    #   "戻り値": {"out": "(損失, 勾配のリスト, logits)"}
    # }
    def _run(self, kind: str, bf16: bool):
        torch.manual_seed(11)
        model = models.build_model(_spec(kind))
        model.train()
        g = torch.Generator().manual_seed(5)
        x = torch.randn(8, IN_DIM, generator=g)
        pi = torch.softmax(torch.randn(8, POLICY_DIM, generator=g), dim=1)
        v = torch.tanh(torch.randn(8, generator=g))
        with torch.autocast(device_type="cpu", dtype=torch.bfloat16, enabled=bf16):
            logits, value = model(x)
        log_probs = torch.log_softmax(logits.float(), dim=1)
        loss = -(pi * log_probs).sum(dim=1).mean() + ((value.float() - v) ** 2).mean()
        loss.backward()
        return loss.detach(), [p.grad.detach().clone() for p in model.parameters()], logits.detach()

    # {
    #   "責務": {"test_bf16_finite": "bf16 autocast で損失と全勾配が有限になり、logits が bf16 になる"},
    #   "処理": ["各モデルで bf16 を実行して検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_bf16_finite(self) -> None:
        for kind in KINDS:
            with self.subTest(kind=kind):
                loss, grads, logits = self._run(kind, True)
                self.assertTrue(torch.isfinite(loss))
                self.assertEqual(logits.dtype, torch.bfloat16)
                for grad in grads:
                    self.assertTrue(torch.isfinite(grad).all())

    # {
    #   "責務": {"test_bf16_matches_float32": "float32 と bf16 autocast の損失・勾配が許容誤差内で一致する"},
    #   "処理": ["両方を実行する", "損失は絶対差、勾配は全体のノルム比で比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_bf16_matches_float32(self) -> None:
        for kind in KINDS:
            with self.subTest(kind=kind):
                loss32, grads32, _ = self._run(kind, False)
                loss16, grads16, _ = self._run(kind, True)
                self.assertLess(abs(float(loss32) - float(loss16)), 0.1)
                flat32 = torch.cat([g.flatten() for g in grads32])
                flat16 = torch.cat([g.float().flatten() for g in grads16])
                rel = float((flat32 - flat16).norm() / flat32.norm().clamp_min(1e-12))
                self.assertLess(rel, 0.15, f"勾配の相対誤差 {rel}")


# {
#   "責務": {"CudaUnverifiedTest": "未検証（実 CUDA 上の数値・cuDNN）。GPU がある時だけ走る"}
# }
@NEEDS_TORCH
@unittest.skipUnless(
    torch is not None and torch.cuda.is_available(),
    "未検証: CUDA が使えない環境のため実 CUDA の数値は確認していません（Issue #428）",
)
class CudaUnverifiedTest(unittest.TestCase):
    # {
    #   "責務": {"test_unverified_cuda_matches_cpu": "未検証: 実 CUDA の float32 順伝播が CPU と許容誤差内で一致する"},
    #   "処理": ["同じ seed のモデルを cpu と cuda で動かして比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_unverified_cuda_matches_cpu(self) -> None:
        for kind in KINDS:
            with self.subTest(kind=kind):
                torch.manual_seed(2)
                cpu_model = models.build_model(_spec(kind)).eval()
                cuda_model = models.build_model(_spec(kind)).eval()
                cuda_model.load_state_dict(cpu_model.state_dict())
                cuda_model.cuda()
                x = torch.randn(8, IN_DIM)
                with torch.no_grad():
                    ref, _ = cpu_model(x)
                    out, _ = cuda_model(x.cuda())
                self.assertTrue(torch.allclose(ref, out.cpu(), atol=1e-3, rtol=1e-3))

    # {
    #   "責務": {"test_unverified_cuda_bf16_finite": "未検証: 実 CUDA の bf16 autocast で損失と勾配が有限になる"},
    #   "処理": ["trainer.train を device=gpu で 1 エポック流す"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_unverified_cuda_bf16_finite(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            cfg = trainer.TrainConfig(_spec("resnet"), seed=1, batch_size=6, chunk_rows=12)
            result = trainer.train(cfg, _make_plan(Path(tmp)), device.resolve_device("gpu", environ={}))
        self.assertEqual(result["device"]["name"], "gpu")
        self.assertTrue(np.isfinite(result["history"][0]["mean_loss"]))


if __name__ == "__main__":
    unittest.main()
