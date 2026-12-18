"""生徒（Deployable Student）と蒸留学習（損失の分離・再開・デバイス）の検査（Issue #316）。"""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

import numpy as np
import torch

from support import make_sample  # noqa: E402
from privileged_distill.dataset import TeacherSample, write_student_shard  # noqa: E402
from privileged_distill.distill import DistillConfig, DistillStage, distill_loss, train_student  # noqa: E402
from privileged_distill.firewall import DeployInput  # noqa: E402
from privileged_distill.student import StudentNet, input_dim, student_fn  # noqa: E402
from learning_core.device import resolve_device  # noqa: E402
from yuna.config import yuna_schema  # noqa: E402

N_IN = 8 + 5 + 3 + 1
POLICY_DIM = 5


# {
#   "責務": {"_toy_shards": "蒸留用の小さな shard を 2 つ（易しい段・全体）作る"},
#   "処理": ["同じ乱数の観測から 2 種の shard を書く"],
#   "引数": {"tmp": "作業場所", "rows": "行数"},
#   "戻り値": {"easy": "易しい段の shard", "all": "全体の shard"}
# }
def _toy_shards(tmp: Path, rows: int = 12):
    rng = np.random.default_rng(7)
    samples = [make_sample(rng) for _ in range(rows)]
    schema = yuna_schema()
    easy, _ = write_student_shard(samples[: rows // 2], schema, tmp / "easy.npz", source="yuna_league")
    full, _ = write_student_shard(samples, schema, tmp / "all.npz", source="yuna_league")
    return easy, full


class StudentDistillTest(unittest.TestCase):
    # {
    #   "責務": {"test_student_output_shapes_and_ranges": "生徒の出力の形と値域を確かめる"},
    #   "処理": ["ランダムな入力で forward し、方策の和・不確実性の非負を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_student_output_shapes_and_ranges(self):
        torch.manual_seed(0)
        net = StudentNet(N_IN, POLICY_DIM, width=4, depth=1)
        logits, value, unc = net(torch.randn(6, N_IN))
        self.assertEqual(tuple(logits.shape), (6, POLICY_DIM))
        self.assertEqual(tuple(value.shape), (6,))
        self.assertTrue(bool((unc >= 0).all()))
        rng = np.random.default_rng(1)
        s = make_sample(rng)
        di = DeployInput.from_mapping(yuna_schema(), s.deploy)
        out = student_fn(net)(di)
        self.assertAlmostEqual(float(out.policy.sum()), 1.0, places=5)
        self.assertEqual(input_dim(yuna_schema(), s.deploy), N_IN)

    # {
    #   "責務": {"test_distill_loss_terms_are_separate": "教師の損失と自己対局結果の損失が別項で、重み 0 で消えることを確かめる"},
    #   "処理": ["result が NaN の行を含めて損失を計算し、w_result を 0 にすると結果項の影響が消えることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_distill_loss_terms_are_separate(self):
        torch.manual_seed(0)
        logits = torch.randn(4, POLICY_DIM)
        value = torch.tanh(torch.randn(4))
        unc = torch.rand(4)
        pi = torch.softmax(torch.randn(4, POLICY_DIM), dim=1)
        batch = {
            "pi": pi,
            "v": torch.tensor([0.1, -0.2, 0.3, 0.0]),
            "result": torch.tensor([1.0, float("nan"), -1.0, float("nan")]),
            "weight": torch.ones(4),
            "unc": torch.rand(4),
        }
        cfg = DistillConfig(n_in=N_IN, policy_dim=POLICY_DIM, w_result=0.5)
        terms = distill_loss(logits, value, unc, batch, cfg)
        self.assertIn("value_result", terms)
        zero = DistillConfig(n_in=N_IN, policy_dim=POLICY_DIM, w_result=0.0)
        total_zero = distill_loss(logits, value, unc, batch, zero)["total"]
        expected = (
            zero.w_policy * terms["policy_kl"] + zero.w_value * terms["value_teacher"] + zero.w_unc * terms["uncertainty"]
        )
        self.assertAlmostEqual(float(total_zero), float(expected), places=5)

    # {
    #   "責務": {"test_train_and_resume_match_one_shot": "途中で止めて再開しても一括実行と同じ重みになることを確かめる"},
    #   "処理": ["2 段・計 3 エポックを一括で学習し、1 エポック後に止めて再開した結果の要約を比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_train_and_resume_match_one_shot(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            easy, full = _toy_shards(tmp)
            cfg = DistillConfig(n_in=N_IN, policy_dim=POLICY_DIM, width=4, depth=1, seed=3, batch_size=5)
            stages = [DistillStage("easy", 1, (easy,)), DistillStage("all", 2, (full,))]
            one = train_student(cfg, stages, requested_device="cpu", ckpt_dir=tmp / "one")
            self.assertTrue(one["completed"])
            self.assertEqual(one["total_epochs"], 3)
            first = train_student(cfg, stages, requested_device="cpu", ckpt_dir=tmp / "two", max_epochs_this_run=1)
            self.assertFalse(first["completed"])
            second = train_student(cfg, stages, requested_device="cpu", ckpt_dir=tmp / "two")
            self.assertTrue(second["completed"])
            self.assertEqual(second["resumed_from"], 1)
            self.assertEqual(one["params_digest"], second["params_digest"])
            self.assertEqual([h["stage"] for h in one["history"]], ["easy", "all", "all"])

    # {
    #   "責務": {"test_resume_rejects_changed_plan": "設定が変わった再開を拒否することを確かめる"},
    #   "処理": ["同じ ckpt に別の seed で再開すると ValueError になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_resume_rejects_changed_plan(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            easy, full = _toy_shards(tmp)
            stages = [DistillStage("all", 2, (full,))]
            cfg = DistillConfig(n_in=N_IN, policy_dim=POLICY_DIM, width=4, depth=1, seed=3, batch_size=5)
            train_student(cfg, stages, requested_device="cpu", ckpt_dir=tmp / "c", max_epochs_this_run=1)
            other = DistillConfig(n_in=N_IN, policy_dim=POLICY_DIM, width=4, depth=1, seed=4, batch_size=5)
            with self.assertRaises(ValueError):
                train_student(other, stages, requested_device="cpu", ckpt_dir=tmp / "c")

    # {
    #   "責務": {"test_evaluate_kl_is_nonnegative": "生徒と教師の方策の平均 KL が 0 以上で有限であることを確かめる"},
    #   "処理": ["toy の shard で KL を計算し、値域を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_evaluate_kl_is_nonnegative(self):
        from privileged_distill.distill import evaluate_kl

        torch.manual_seed(0)
        with tempfile.TemporaryDirectory() as tmp:
            _, full = _toy_shards(Path(tmp))
            net = StudentNet(N_IN, POLICY_DIM, width=4, depth=1)
            kl = evaluate_kl(net, [full])
        self.assertTrue(np.isfinite(kl))
        self.assertGreaterEqual(kl, -1e-6)

    # {
    #   "責務": {"test_amp_is_off_on_cpu": "CPU の経路では bf16 の自動混合精度が無効で、結果にその旨が残ることを確かめる"},
    #   "処理": ["CPU で学習し、amp が偽であること、混合精度の文脈が何もしないことを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_amp_is_off_on_cpu(self):
        from privileged_distill.distill import _autocast

        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            easy, _ = _toy_shards(tmp)
            cfg = DistillConfig(n_in=N_IN, policy_dim=POLICY_DIM, width=4, depth=1, seed=5, batch_size=6)
            result = train_student(cfg, [DistillStage("easy", 1, (easy,))], requested_device="cpu")
        self.assertFalse(result["amp"])
        device = resolve_device("cpu")
        with _autocast(torch, device):
            value = torch.ones(2) * 2
        self.assertEqual(float(value.sum()), 4.0)

    # {
    #   "責務": {"test_device_falls_back_to_cpu": "GPU を要求しても無ければ CPU へ落ち、理由が残ることを確かめる"},
    #   "処理": ["gpu を要求し、CUDA が無い環境で cpu になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_device_falls_back_to_cpu(self):
        if torch.cuda.is_available():
            self.skipTest("この環境には GPU があるため、CPU への落ち方は検査しません")
        device = resolve_device("gpu")
        self.assertEqual(device.name, "cpu")
        self.assertTrue(device.fallback_reason)


if __name__ == "__main__":
    unittest.main()
