"""trainer_contract.py の検査（学習方式の設定、学習sample、checkpoint の照合、純粋計算）を行う unittest。"""

from __future__ import annotations

import copy
import math
import sys
import unittest
from pathlib import Path

# tools/trainer_family を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "trainer_family"))

import trainer_contract as tc  # noqa: E402


# {
#   "責務": {"valid_sample": "全項目を満たす学習sampleの例を作る"},
#   "処理": ["policy と value の両方を持つ teacher_target を作る", "観測行動は move_usi だけで別項目に置く"],
#   "引数": {},
#   "戻り値": {"sample": "検査に合格する学習sample"},
#   "副作用": {}
# }
def valid_sample() -> dict:
    return {
        "sample_id": "sample-0001",
        "observed_action": {"move_usi": "7g7f"},
        "teacher_target": {"policy": {"7g7f": 0.6, "2g2f": 0.4}, "value": 0.25},
        "source": {"type": "self_play", "id": "run-01", "strength": 0.8},
        "confidence": 0.5,
        "relabel_history": [{"method": "engine_eval", "version": 2}],
        "provenance": {"dataset_version": "ds-2026-12", "source_id": "games-0001"},
    }


# {
#   "責務": {"valid_spec": "検査に合格する学習設定（n_step）の例を作る"},
#   "処理": ["n_step の必須項目 n_steps を含めて作る"],
#   "引数": {},
#   "戻り値": {"spec": "検査に合格する学習設定"},
#   "副作用": {}
# }
def valid_spec() -> tc.TrainerSpec:
    return tc.TrainerSpec(
        family="n_step",
        seed=7,
        dataset_version="ds-2026-12",
        hyperparameters={"n_steps": 3},
    )


class FamilyTableTest(unittest.TestCase):
    # {
    #   "責務": {"test_families_cover_issue_list": "Issue #211 の対象一覧に対応する12方式が揃っていることを確かめる"},
    #   "処理": ["方式の数と、各表の鍵が FAMILIES と一致することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_families_cover_issue_list(self) -> None:
        self.assertEqual(len(tc.FAMILIES), 12)
        self.assertEqual(set(tc.FAMILY_TARGETS), set(tc.FAMILIES))

    # {
    #   "責務": {"test_defaults_follow_existing_template": "割引率と trace 減衰の既定値が既存テンプレートの値と一致することを確かめる"},
    #   "処理": ["DEFAULT_DISCOUNT と DEFAULT_TRACE_DECAY を既存の値 0.99 と 0.8 と比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_defaults_follow_existing_template(self) -> None:
        self.assertEqual(tc.DEFAULT_DISCOUNT, 0.99)
        self.assertEqual(tc.DEFAULT_TRACE_DECAY, 0.8)


class SampleValidationTest(unittest.TestCase):
    # {
    #   "責務": {"test_valid_sample_passes": "正しい学習sampleが問題なく通ることを確かめる"},
    #   "処理": ["validate_sample の結果が空であることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_valid_sample_passes(self) -> None:
        self.assertEqual(tc.validate_sample(valid_sample()), [])
        self.assertEqual(tc.validate_sample(valid_sample(), "policy_value"), [])

    # {
    #   "責務": {"test_observed_action_is_separate_from_teacher": "観測行動を教師値の辞書へ混ぜると拒否されることを確かめる"},
    #   "処理": ["teacher_target に move_usi を入れた sample を検査する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_observed_action_is_separate_from_teacher(self) -> None:
        sample = valid_sample()
        sample["teacher_target"]["move_usi"] = "7g7f"
        problems = tc.validate_sample(sample)
        self.assertTrue(any("move_usi" in p for p in problems))

    # {
    #   "責務": {"test_invalid_samples_are_rejected": "不正な学習sampleが拒否されることを、項目ごとに確かめる"},
    #   "処理": ["項目を1つずつ壊した sample を検査し、問題が1件以上出ることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_invalid_samples_are_rejected(self) -> None:
        def mutate(path: list, value: object) -> dict:
            sample = valid_sample()
            node = sample
            for key in path[:-1]:
                node = node[key]
            node[path[-1]] = value
            return sample

        cases = {
            "観測行動が空": mutate(["observed_action", "move_usi"], ""),
            "確率の合計が1でない": mutate(["teacher_target", "policy"], {"7g7f": 0.3, "2g2f": 0.3}),
            "負の確率": mutate(["teacher_target", "policy"], {"7g7f": -0.5, "2g2f": 1.5}),
            "value の範囲外": mutate(["teacher_target", "value"], 1.5),
            "未知の生成元": mutate(["source", "type"], "relabel"),
            "強さが範囲外": mutate(["source", "strength"], 1.2),
            "信頼度が NaN": mutate(["confidence"], float("nan")),
            "relabel の版が0": mutate(["relabel_history"], [{"method": "engine_eval", "version": 0}]),
            "provenance が空": mutate(["provenance", "dataset_version"], ""),
            "未知の項目": mutate(["extra"], 1),
        }
        for name, sample in cases.items():
            with self.subTest(case=name):
                self.assertTrue(tc.validate_sample(sample), name)

    # {
    #   "責務": {"test_family_requirements": "学習方式ごとに必要な教師値・生成元・task_id が検査されることを確かめる"},
    #   "処理": ["policy だけの sample を policy_value で拒否する", "self_play の sample を distillation で拒否する", "multi_task は task_id を要求する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_family_requirements(self) -> None:
        sample = valid_sample()
        del sample["teacher_target"]["value"]
        self.assertTrue(tc.validate_sample(sample, "policy_value"))
        self.assertEqual(tc.validate_sample(sample, "policy"), [])
        self.assertTrue(tc.validate_sample(valid_sample(), "distillation"))
        self.assertTrue(tc.validate_sample(valid_sample(), "multi_task"))
        with_task = valid_sample()
        with_task["task_id"] = "opening"
        self.assertEqual(tc.validate_sample(with_task, "multi_task"), [])
        self.assertTrue(tc.validate_sample(valid_sample(), "unknown_family"))

    # {
    #   "責務": {"test_sample_weight_is_strength_times_confidence": "sample の重みが強さと信頼度の積になり、relabel では変わらないことを確かめる"},
    #   "処理": ["0.8 × 0.5 = 0.4 を見る", "relabel 履歴を増やしても重みが変わらないことを見る", "不正な sample で例外になることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_sample_weight_is_strength_times_confidence(self) -> None:
        sample = valid_sample()
        self.assertAlmostEqual(tc.sample_weight(sample), 0.4)
        sample["relabel_history"].append({"method": "rescore", "version": 1})
        self.assertAlmostEqual(tc.sample_weight(sample), 0.4)
        sample["confidence"] = 2.0
        with self.assertRaises(tc.TrainerContractError):
            tc.sample_weight(sample)


class SpecAndResumeTest(unittest.TestCase):
    # {
    #   "責務": {"test_defaults_fill_before_hash": "既定値を明示した設定と省略した設定が同じ識別子になることを確かめる"},
    #   "処理": ["td_lambda で trace_decay を省略した場合と既定値を書いた場合の hash を比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_defaults_fill_before_hash(self) -> None:
        omitted = tc.TrainerSpec("td_lambda", 1, "ds", {})
        explicit = tc.TrainerSpec(
            "td_lambda", 1, "ds", {"discount": 0.99, "trace_decay": 0.8}
        )
        self.assertEqual(tc.config_hash(omitted), tc.config_hash(explicit))
        self.assertTrue(tc.config_hash(omitted).startswith("trainer_family/td_lambda/sha256="))

    # {
    #   "責務": {"test_hash_changes_with_seed_and_key_order_is_fixed": "種を変えると識別子が変わり、設定の並び順では変わらないことを確かめる"},
    #   "処理": ["seed を変えた hash が異なることを見る", "hyperparameters の挿入順を変えても同じ hash になることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_hash_changes_with_seed_and_key_order_is_fixed(self) -> None:
        base = tc.TrainerSpec("ensemble", 1, "ds", {"member_count": 3, "discount": 0.9})
        other_seed = tc.TrainerSpec("ensemble", 2, "ds", {"member_count": 3, "discount": 0.9})
        reordered = tc.TrainerSpec("ensemble", 1, "ds", {"discount": 0.9, "member_count": 3})
        self.assertNotEqual(tc.config_hash(base), tc.config_hash(other_seed))
        self.assertEqual(tc.config_hash(base), tc.config_hash(reordered))

    # {
    #   "責務": {"test_invalid_specs_are_rejected": "不正な学習設定が拒否されることを確かめる"},
    #   "処理": ["方式・seed・dataset 版・必須項目・範囲を壊した設定を検査する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_invalid_specs_are_rejected(self) -> None:
        cases = {
            "未知の方式": tc.TrainerSpec("unknown", 1, "ds", {}),
            "seed が負": tc.TrainerSpec("td", -1, "ds", {}),
            "dataset 版が空": tc.TrainerSpec("td", 1, " ", {}),
            "n_steps が無い": tc.TrainerSpec("n_step", 1, "ds", {}),
            "n_steps が0": tc.TrainerSpec("n_step", 1, "ds", {"n_steps": 0}),
            "trace_decay が1超": tc.TrainerSpec("td_lambda", 1, "ds", {"trace_decay": 1.5}),
            "discount が0": tc.TrainerSpec("td", 1, "ds", {"discount": 0.0}),
            "member_count が1": tc.TrainerSpec("ensemble", 1, "ds", {"member_count": 1}),
            "teacher_id が無い": tc.TrainerSpec("distillation", 1, "ds", {}),
            "task_ids が重複": tc.TrainerSpec("multi_task", 1, "ds", {"task_ids": ["a", "a"]}),
            "awr_beta が0": tc.TrainerSpec("offline_awr", 1, "ds", {"awr_beta": 0.0}),
        }
        for name, spec in cases.items():
            with self.subTest(case=name):
                self.assertTrue(tc.validate_spec(spec), name)
                with self.assertRaises(tc.TrainerContractError):
                    tc.config_hash(spec)

    # {
    #   "責務": {"test_resume_checks_hash_and_dataset_version": "再開時に設定識別子と dataset 版を照合することを確かめる"},
    #   "処理": ["一致する場合は例外にならないことを見る", "識別子・dataset 版の不一致で ResumeMismatchError になることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_resume_checks_hash_and_dataset_version(self) -> None:
        spec = valid_spec()
        saved = tc.config_hash(spec)
        tc.check_resume(spec, saved, "ds-2026-12")
        with self.assertRaises(tc.ResumeMismatchError):
            tc.check_resume(spec, saved + "x", "ds-2026-12")
        with self.assertRaises(tc.ResumeMismatchError):
            tc.check_resume(spec, saved, "ds-2026-11")


class PureComputationTest(unittest.TestCase):
    # {
    #   "責務": {"test_n_step_return_hand_value": "n-step の収益が手計算の値と一致することを確かめる"},
    #   "処理": ["報酬 [1,0,2]、末尾 4、γ=0.5 の収益 2.0 を見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_n_step_return_hand_value(self) -> None:
        self.assertAlmostEqual(tc.n_step_return([1.0, 0.0, 2.0], 4.0, 0.5), 2.0)

    # {
    #   "責務": {"test_lambda_zero_is_one_step_td": "λ=0 の λ-return が1段 TD（r_t + γV_{t+1}）と一致することを確かめる"},
    #   "処理": ["各時刻で r_t + γ values[t] と比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_lambda_zero_is_one_step_td(self) -> None:
        rewards = [0.5, -1.0, 1.0]
        values = [0.2, 0.4, -0.3]
        got = tc.lambda_return(rewards, values, 0.9, 0.0)
        for t, g in enumerate(got):
            self.assertAlmostEqual(g, rewards[t] + 0.9 * values[t])

    # {
    #   "責務": {"test_lambda_one_is_n_step": "λ=1 の λ-return が各時刻の n-step 収益と一致することを確かめる"},
    #   "処理": ["時刻 t の残りの報酬と末尾の bootstrap から n_step_return を作り、λ-return と比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_lambda_one_is_n_step(self) -> None:
        rewards = [0.5, -1.0, 1.0, 0.25]
        values = [0.2, 0.4, -0.3, 0.1]
        got = tc.lambda_return(rewards, values, 0.9, 1.0)
        for t in range(len(rewards)):
            expected = tc.n_step_return(rewards[t:], values[-1], 0.9)
            self.assertAlmostEqual(got[t], expected)

    # {
    #   "責務": {"test_lambda_half_hand_value": "λ=0.5 の λ-return が手計算の値と一致することを確かめる"},
    #   "処理": ["報酬 [1,1]、値 [0,0]、γ=1、λ=0.5 の結果 [1.5, 1.0] を見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_lambda_half_hand_value(self) -> None:
        got = tc.lambda_return([1.0, 1.0], [0.0, 0.0], 1.0, 0.5)
        self.assertAlmostEqual(got[0], 1.5)
        self.assertAlmostEqual(got[1], 1.0)

    # {
    #   "責務": {"test_return_inputs_are_checked": "収益の入力（報酬・割引率・値の長さ・λ）が不正なら拒否されることを確かめる"},
    #   "処理": ["空の報酬、割引率0、値の長さ不一致、λ範囲外を検査する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_return_inputs_are_checked(self) -> None:
        with self.assertRaises(tc.TrainerContractError):
            tc.n_step_return([], 0.0, 0.9)
        with self.assertRaises(tc.TrainerContractError):
            tc.n_step_return([1.0], 0.0, 0.0)
        with self.assertRaises(tc.TrainerContractError):
            tc.lambda_return([1.0, 1.0], [0.0], 0.9, 0.5)
        with self.assertRaises(tc.TrainerContractError):
            tc.lambda_return([1.0], [0.0], 0.9, 1.5)

    # {
    #   "責務": {"test_advantage_weight": "AWR の重みが exp(A/β) と上限で決まり、大きな A でもオーバーフローしないことを確かめる"},
    #   "処理": ["A=0 で1、A=ln2 で2（β=1）を見る", "上限で頭打ちになることを見る", "A が非常に大きくても上限を返すことを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_advantage_weight(self) -> None:
        self.assertAlmostEqual(tc.advantage_weight(0.0, 1.0, 20.0), 1.0)
        self.assertAlmostEqual(tc.advantage_weight(math.log(2.0), 1.0, 20.0), 2.0)
        self.assertAlmostEqual(tc.advantage_weight(10.0, 1.0, 20.0), 20.0)
        self.assertAlmostEqual(tc.advantage_weight(1e6, 1.0, 20.0), 20.0)
        self.assertGreaterEqual(tc.advantage_weight(-1000.0, 1.0, 20.0), 0.0)
        with self.assertRaises(tc.TrainerContractError):
            tc.advantage_weight(1.0, 0.0, 20.0)


class TrainerProtocolTest(unittest.TestCase):
    # {
    #   "責務": {"test_protocol_has_four_operations": "共通 Trainer の I/F が4操作を持つことを確かめる"},
    #   "処理": ["TrainerContract の属性に train_epoch・predict・save_state・restore_state があることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_protocol_has_four_operations(self) -> None:
        for name in ("train_epoch", "predict", "save_state", "restore_state"):
            self.assertTrue(hasattr(tc.TrainerContract, name), name)


if __name__ == "__main__":
    unittest.main()
