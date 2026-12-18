"""Privilege Firewall と visibility-aware schema の検査（Issue #316）。"""

from __future__ import annotations

import unittest

import numpy as np

from support import make_deploy, make_sample  # noqa: E402  (tests/yuna の補助)
from privileged_distill.firewall import DeployInput, FeatureSpec, FirewallViolation, Schema, StudentOutput, Visibility, run_student, split_sample
from yuna.config import yuna_schema


class FirewallTest(unittest.TestCase):
    # {
    #   "責務": {"test_privileged_key_rejected": "生徒入力に特権項目を渡すと拒否されることを確かめる"},
    #   "処理": ["expert_outputs を含めて from_mapping を呼ぶ"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_privileged_key_rejected(self):
        rng = np.random.default_rng(0)
        mapping = make_deploy(rng)
        mapping["expert_outputs"] = np.zeros(3)
        with self.assertRaises(FirewallViolation):
            DeployInput.from_mapping(yuna_schema(), mapping)

    # {
    #   "責務": {"test_missing_and_unknown_rejected": "不足項目と未知項目を拒否することを確かめる"},
    #   "処理": ["不足の観測値と未知の項目名で from_mapping を呼ぶ"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_missing_and_unknown_rejected(self):
        rng = np.random.default_rng(1)
        mapping = make_deploy(rng)
        del mapping["legal_mask"]
        with self.assertRaises(FirewallViolation):
            DeployInput.from_mapping(yuna_schema(), mapping)
        mapping = make_deploy(rng)
        mapping["unknown_thing"] = 1.0
        with self.assertRaises(FirewallViolation):
            DeployInput.from_mapping(yuna_schema(), mapping)

    # {
    #   "責務": {"test_direct_construction_rejected": "DeployInput を直接組み立てられないことを確かめる"},
    #   "処理": ["トークン無しでコンストラクタを呼ぶ"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_direct_construction_rejected(self):
        with self.assertRaises(FirewallViolation):
            DeployInput(object(), "v", (), {}, np.zeros(0))

    # {
    #   "責務": {"test_run_student_type_boundary": "生徒関数が DeployInput 以外を受けないことを確かめる"},
    #   "処理": ["辞書を渡す場合と、StudentOutput 以外を返す場合を検査する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_run_student_type_boundary(self):
        with self.assertRaises(FirewallViolation):
            run_student(lambda x: None, {"board_planes": 1})
        rng = np.random.default_rng(2)
        di = DeployInput.from_mapping(yuna_schema(), make_deploy(rng))
        with self.assertRaises(FirewallViolation):
            run_student(lambda x: None, di)
        out = run_student(lambda x: StudentOutput(np.full(5, 0.2), 0.0, 0.1, 1.6), di)
        self.assertAlmostEqual(out.value, 0.0)

    # {
    #   "責務": {"test_split_sample_separates": "観測値が生徒側と特権側に正しく分かれることを確かめる"},
    #   "処理": ["1 サンプルを分けて、項目の所属を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_split_sample_separates(self):
        rng = np.random.default_rng(3)
        s = make_sample(rng)
        raw = {**s.deploy, **s.privileged}
        deploy, privileged = split_sample(yuna_schema(), raw)
        self.assertEqual(set(deploy), set(yuna_schema().deploy_names()))
        self.assertIn("expert_outputs", privileged)
        self.assertNotIn("expert_outputs", deploy)

    # {
    #   "責務": {"test_schema_rules": "schema の重複・空の版・未知の可視性を拒否することを確かめる"},
    #   "処理": ["不正な schema を作って例外を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_schema_rules(self):
        with self.assertRaises(FirewallViolation):
            Schema("v", (FeatureSpec("a", Visibility.DEPLOY_VISIBLE), FeatureSpec("a", Visibility.TARGET_ONLY)))
        with self.assertRaises(FirewallViolation):
            Schema("", (FeatureSpec("a", Visibility.DEPLOY_VISIBLE),))
        with self.assertRaises(FirewallViolation):
            FeatureSpec("a", "DEPLOY")  # 文字列の可視性は拒否する
        self.assertEqual(yuna_schema().privileged_names().count("expert_outputs"), 1)


if __name__ == "__main__":
    unittest.main()
