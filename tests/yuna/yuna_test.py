"""ユナ固有の検査: マニフェスト・Registry 登録・ゲート・メリースライム I/F・自分のリーグ学習（Issue #316）。"""

from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import numpy as np

from support import make_sample  # noqa: E402
from privileged_distill import PRESET_ID  # noqa: E402
from privileged_distill.firewall import StudentOutput  # noqa: E402
from privileged_distill.distill import DistillConfig  # noqa: E402
from privileged_distill.leakage import LeakageResult  # noqa: E402
from privileged_distill.teacher import TeacherCommittee  # noqa: E402
from yuna.config import config_hash, load_manifest, yuna_schema  # noqa: E402
from yuna.gate import Z_95, same_deploy_compute_gate, wilson_lower  # noqa: E402
from yuna.league import HEADER, participant_fields, register_participant  # noqa: E402
from yuna.merry_slime import MerrySlimeExpert, make_reply  # noqa: E402
from yuna.pipeline import LEAGUE_PREFIX, assistant_targets, run_yuna_ablation, run_yuna_cycles, run_yuna_training, select_own_league  # noqa: E402
from privileged_distill.ablation import AblationCase  # noqa: E402
from privileged_distill.teacher import soften  # noqa: E402

MANIFEST = Path(__file__).resolve().parents[2] / "official" / "yuna" / "manifest.json"
N_IN = 8 + 5 + 3 + 1


class YunaTest(unittest.TestCase):
    # {
    #   "責務": {"test_manifest_is_valid": "公式マニフェストが Preset・schema・リーグ規則・hash の検査を通ることを確かめる"},
    #   "処理": ["実ファイルを読み、Preset が汎用 Preset と一致することを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_manifest_is_valid(self):
        m = load_manifest(MANIFEST)
        self.assertEqual(m.data["preset"], PRESET_ID)
        self.assertEqual(m.data["issue"], 316)
        self.assertTrue(m.data["league"]["own_league_only"])

    # {
    #   "責務": {"test_manifest_rejects_privileged_student_input": "生徒入力に特権項目を書くと読込が拒否されることを確かめる"},
    #   "処理": ["一時ファイルに特権項目を入れた manifest を書いて読む"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_manifest_rejects_privileged_student_input(self):
        data = json.loads(MANIFEST.read_text(encoding="utf-8"))
        data["student_inputs"].append("expert_outputs")
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "m.json"
            p.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(ValueError):
                load_manifest(p)

    # {
    #   "責務": {"test_registry_registration_is_idempotent": "Registry 登録の ID が規則どおりで、2 回目は行を増やさないことを確かめる"},
    #   "処理": ["登録を 2 回行い、行数と header を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_registry_registration_is_idempotent(self):
        m = load_manifest(MANIFEST)
        fields = participant_fields(m)
        self.assertTrue(fields["id"].startswith("sha256:"))
        self.assertEqual(len(fields["id"]), len("sha256:") + 64)
        with tempfile.TemporaryDirectory() as tmp:
            reg = Path(tmp) / "registry.tsv"
            self.assertTrue(register_participant(reg, m))
            self.assertFalse(register_participant(reg, m))
            lines = reg.read_text(encoding="utf-8").splitlines()
        self.assertEqual(lines[0], HEADER)
        self.assertEqual(len(lines), 2)
        self.assertEqual(lines[1].split("\t")[0], fields["id"])

    # {
    #   "責務": {"test_config_hash_matches_registry_rule": "設定 hash が canonical JSON の SHA-256 と一致することを確かめる"},
    #   "処理": ["既知の辞書の hash を手計算の canonical 文字列と比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_config_hash_matches_registry_rule(self):
        import hashlib

        expected = "sha256:" + hashlib.sha256(b'{"a":"1","b":"2"}').hexdigest()
        self.assertEqual(config_hash({"b": "2", "a": "1"}), expected)

    # {
    #   "責務": {"test_wilson_and_gate": "Wilson 下限の値と、ゲートの合否の規則を確かめる"},
    #   "処理": ["60 勝 100 敗の下限、同点の下限、各不合格理由を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_wilson_and_gate(self):
        self.assertAlmostEqual(wilson_lower(60, 100), 0.5019, places=3)
        self.assertLess(wilson_lower(50, 100), 0.5)
        self.assertGreater(Z_95, 1.95)
        ok = [LeakageResult("a", True, "")]
        self.assertTrue(same_deploy_compute_gate(70, 100, 1.0, 1.0, ok).passed)
        self.assertFalse(same_deploy_compute_gate(70, 100, 2.0, 1.0, ok).passed)
        self.assertFalse(same_deploy_compute_gate(70, 100, 1.0, 1.0, [LeakageResult("a", False, "")]).passed)
        g = same_deploy_compute_gate(50, 100, 1.0, 1.0, ok)
        self.assertIn("勝率の下限が 0.5 以下", g.reasons)

    # {
    #   "責務": {"test_merry_slime_adapter": "メリースライムの出力が Expert I/F に正しく変換されることを確かめる"},
    #   "処理": ["辞書の方策を密なベクトルにし、添字の範囲外を拒否し、返却形式を作る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_merry_slime_adapter(self):
        def engine(state, budget):
            return {"policy": {0: 2.0, 3: 1.0}, "value": 0.4, "nodes": 500}

        expert = MerrySlimeExpert(engine, policy_dim=5, cost_per_node=0.01)
        out = expert.evaluate(None, 100.0)
        self.assertAlmostEqual(float(out.policy.sum()), 1.0)
        self.assertAlmostEqual(out.cost, 5.0)
        bad = MerrySlimeExpert(lambda s, b: {"policy": {9: 1.0}, "value": 0.0, "nodes": 1}, policy_dim=5)
        with self.assertRaises(ValueError):
            bad.evaluate(None, 1.0)
        committee = TeacherCommittee([expert], units=100.0)
        target = committee.evaluate(None)
        student = StudentOutput(np.full(5, 0.2), 0.1, 2.0, 1.6)
        reply = make_reply(student, target, "yuna_league:L1")
        self.assertTrue(reply.need_stronger_expert)
        self.assertEqual(reply.provenance, "yuna_league:L1")
        self.assertGreaterEqual(reply.teacher_student_gap, 0.0)

    # {
    #   "責務": {"test_own_league_selection": "他個体の棋譜が学習に入らないことを確かめる"},
    #   "処理": ["自分と他者のサンプルを混ぜ、自分の分だけが残り件数が返ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_own_league_selection(self):
        rng = np.random.default_rng(0)
        mine = [make_sample(rng, provenance=LEAGUE_PREFIX + "L1") for _ in range(2)]
        foreign = [make_sample(rng, provenance=LEAGUE_PREFIX + "OTHER") for _ in range(3)]
        own, excluded = select_own_league(mine + foreign, "L1")
        self.assertEqual(len(own), 2)
        self.assertEqual(excluded, 3)

    # {
    #   "責務": {"test_training_on_own_league_end_to_end": "自分のリーグだけで段階学習し、漏洩検査が全て合格することを確かめる"},
    #   "処理": ["自分と他者の教師サンプルで学習し、除外件数・段の履歴・漏洩検査を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_training_on_own_league_end_to_end(self):
        rng = np.random.default_rng(5)
        samples = [make_sample(rng, provenance=LEAGUE_PREFIX + "L1") for _ in range(8)]
        samples += [make_sample(rng, provenance=LEAGUE_PREFIX + "OTHER") for _ in range(4)]
        cfg = DistillConfig(n_in=N_IN, policy_dim=5, width=4, depth=1, seed=1, batch_size=4)
        with tempfile.TemporaryDirectory() as tmp:
            report = run_yuna_training(samples, "L1", Path(tmp), cfg, epochs_easy=1, epochs_all=1, requested_device="cpu")
        self.assertEqual(report["own_rows"], 8)
        self.assertEqual(report["excluded_foreign_rows"], 4)
        self.assertEqual([h["stage"] for h in report["history"]], ["easy", "all"])
        self.assertTrue(all(item["passed"] for item in report["leakage"]), report["leakage"])
        self.assertEqual(report["device"]["name"], "cpu")

    # {
    #   "責務": {"test_league_cycles_accumulate_own_only": "世代ごとに自分のリーグの分だけが累積し、他個体は毎世代除外されることを確かめる"},
    #   "処理": ["2 世代分の供給を流し、own_rows の増加と excluded_foreign_rows を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_league_cycles_accumulate_own_only(self):
        rng = np.random.default_rng(9)

        def source(cycle):
            own = [make_sample(rng, provenance=LEAGUE_PREFIX + "L1") for _ in range(4)]
            foreign = [make_sample(rng, provenance=LEAGUE_PREFIX + "OTHER") for _ in range(2)]
            return own + foreign

        cfg = DistillConfig(n_in=N_IN, policy_dim=5, width=4, depth=1, seed=2, batch_size=4)
        with tempfile.TemporaryDirectory() as tmp:
            reports = run_yuna_cycles(source, 2, "L1", Path(tmp), cfg, epochs_easy=1, epochs_all=1, requested_device="cpu")
        self.assertEqual([r["own_rows"] for r in reports], [4, 8])
        self.assertEqual([r["excluded_foreign_rows"] for r in reports], [2, 4])
        self.assertEqual([r["cycle"] for r in reports], [0, 1])


    # {
    #   "責務": {"test_pipeline_capacity_and_belief_hooks": "容量を超える行が易しい段から外れ、信念 target の関数が全行に使われることを確かめる"},
    #   "処理": ["容量 0 で学習し、易しい段が空になり得ないことと over_capacity の件数を確かめる", "信念 target の関数の呼び出し回数を数える"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_pipeline_capacity_and_belief_hooks(self):
        rng = np.random.default_rng(11)
        samples = [make_sample(rng, provenance=LEAGUE_PREFIX + "L1") for _ in range(6)]
        cfg = DistillConfig(n_in=N_IN, policy_dim=5, width=4, depth=1, seed=4, batch_size=3)
        calls = []

        def belief(s):
            calls.append(1)
            return s.target

        with tempfile.TemporaryDirectory() as tmp:
            report = run_yuna_training(samples, "L1", Path(tmp), cfg, 1, 1, requested_device="cpu", capacity=0.0, belief_fn=belief)
        self.assertEqual(len(calls), 6)
        self.assertEqual(report["capacity"], 0.0)
        self.assertEqual(report["easy_rows"], 0)
        self.assertEqual(report["over_capacity_rows"], 6)
        self.assertEqual([h["stage"] for h in report["history"]], ["all"])

    # {
    #   "責務": {"test_assistant_targets_mix_and_normalize": "中間教師との混合が和 1 を保ち、元の target と違うことを確かめる"},
    #   "処理": ["サンプルの target を混合し、方策の和と差を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_assistant_targets_mix_and_normalize(self):
        rng = np.random.default_rng(12)
        s = make_sample(rng, provenance=LEAGUE_PREFIX + "L1")
        (mixed,) = assistant_targets([s], 0.5)
        self.assertAlmostEqual(float(mixed.target.soft_policy.sum()), 1.0, places=6)
        self.assertFalse(np.allclose(mixed.target.soft_policy, s.target.soft_policy))
        self.assertAlmostEqual(mixed.target.value, s.target.value)

    # {
    #   "責務": {"test_ablation_entry_point": "ユナの ablation の入口が条件ごとの行を返すことを確かめる"},
    #   "処理": ["固定の専門家で 2 条件を実行し、行数と条件名を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_ablation_entry_point(self):
        from support import FixedExpert

        experts = {"m": FixedExpert("m", [0.6, 0.4], 0.1, cost=2.0)}
        rows = run_yuna_ablation(
            [AblationCase("merry", ("m",), 10.0), AblationCase("merry_b", ("m",), 10.0, use_reanalysis=True)],
            experts,
            [{"board": 1}],
            [],
            lambda case, targets: float(len(targets)),
        )
        self.assertEqual([r.name for r in rows], ["merry", "merry_b"])
        self.assertTrue(all(r.compute_units == 2.0 for r in rows))


if __name__ == "__main__":
    unittest.main()
