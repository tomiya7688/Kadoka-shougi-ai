"""exit_cycle.py の provenance 記録と循環判定を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/learning_core を package として import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import numpy as np  # noqa: E402

from learning_core import exit_cycle  # noqa: E402
from learning_core.exit_targets import ExitTarget  # noqa: E402


# {
#   "責務": {"ExitCycleTest": "世代の provenance 記録の作成、記録の検査、循環の継続判定を確認する"},
#   "処理": ["各関数の正常系と不正入力の拒否を確認する"],
#   "補足": ["数値は許容誤差つきで比べる"]
# }
class ExitCycleTest(unittest.TestCase):
    # {
    #   "責務": {"_target": "テスト用の ExitTarget を作る"},
    #   "処理": ["観測の重みだけを変えた ExitTarget を返す"],
    #   "引数": {"observed_weight": "観測の重み"},
    #   "戻り値": {"target": "ExitTarget"},
    #   "副作用": {}
    # }
    def _target(self, observed_weight: float) -> ExitTarget:
        return ExitTarget(pi=np.array([0.5, 0.5]), v=0.0, observed_weight=observed_weight)

    # {
    #   "責務": {"test_summarize_counts_observed_targets": "重みが 0 より大きい目標だけを観測として数え、平均重みを取ることを確認する"},
    #   "処理": ["重み 0、0.2、0.4 の 3 件から記録を作り、件数と平均を見る"],
    #   "副作用": {}
    # }
    def test_summarize_counts_observed_targets(self) -> None:
        targets = [self._target(0.0), self._target(0.2), self._target(0.4)]
        record = exit_cycle.summarize_generation(targets, 0, "full", "raw")
        self.assertEqual(record.teacher_count, 3)
        self.assertEqual(record.observed_count, 2)
        self.assertAlmostEqual(record.mean_observed_weight, 0.3)
        self.assertEqual(record.generation, 0)
        self.assertEqual(record.expert_label, "full")
        self.assertEqual(record.apprentice_label, "raw")

    # {
    #   "責務": {"test_summarize_without_observation_is_zero": "観測が 0 件の世代では平均重みが 0.0 になることを確認する"},
    #   "処理": ["重み 0 だけの目標から記録を作り、平均と件数を見る"],
    #   "副作用": {}
    # }
    def test_summarize_without_observation_is_zero(self) -> None:
        record = exit_cycle.summarize_generation([self._target(0.0)], 1, "search", "integrated")
        self.assertEqual(record.observed_count, 0)
        self.assertEqual(record.mean_observed_weight, 0.0)

    # {
    #   "責務": {"test_record_rejects_invalid_values": "負の世代番号、観測件数の超過、空の識別名、範囲外の平均重みを拒否することを確認する"},
    #   "処理": ["不正な値を 1 つずつ作り、ValueError を確認する"],
    #   "副作用": {}
    # }
    def test_record_rejects_invalid_values(self) -> None:
        with self.assertRaises(ValueError):
            exit_cycle.ExItGenerationRecord(-1, "full", "raw", 1, 0, 0.0)
        with self.assertRaises(ValueError):
            exit_cycle.ExItGenerationRecord(0, "full", "raw", 1, 2, 0.5)
        with self.assertRaises(ValueError):
            exit_cycle.ExItGenerationRecord(0, "", "raw", 1, 0, 0.0)
        with self.assertRaises(ValueError):
            exit_cycle.ExItGenerationRecord(0, "full", "raw", 1, 1, 1.5)
        with self.assertRaises(ValueError):
            exit_cycle.ExItGenerationRecord(0, "full", "raw", 1, 0, 0.3)

    # {
    #   "責務": {"test_policy_rejects_invalid_values": "世代数の上限 0 と負の最小件数を拒否することを確認する"},
    #   "処理": ["不正な方針を作り、ValueError を確認する"],
    #   "副作用": {}
    # }
    def test_policy_rejects_invalid_values(self) -> None:
        with self.assertRaises(ValueError):
            exit_cycle.ExItCyclePolicy(max_generations=0)
        with self.assertRaises(ValueError):
            exit_cycle.ExItCyclePolicy(min_teacher_count=-1)

    # {
    #   "責務": {"test_decide_proceeds_within_limits": "件数が足り世代数が上限に達していなければ進むことを確認する"},
    #   "処理": ["世代 0 の記録を上限 3 の方針で判定し、進むことを見る"],
    #   "副作用": {}
    # }
    def test_decide_proceeds_within_limits(self) -> None:
        record = exit_cycle.ExItGenerationRecord(0, "full", "raw", 10, 0, 0.0)
        policy = exit_cycle.ExItCyclePolicy(max_generations=3, min_teacher_count=5)
        self.assertTrue(exit_cycle.decide_next_generation(record, policy).proceed)

    # {
    #   "責務": {"test_decide_stops_at_generation_limit": "次の世代番号が上限に達したら止まることを確認する"},
    #   "処理": ["世代 1 の記録を上限 2 の方針で判定し、止まることを見る"],
    #   "副作用": {}
    # }
    def test_decide_stops_at_generation_limit(self) -> None:
        record = exit_cycle.ExItGenerationRecord(1, "full", "raw", 10, 0, 0.0)
        policy = exit_cycle.ExItCyclePolicy(max_generations=2, min_teacher_count=5)
        decision = exit_cycle.decide_next_generation(record, policy)
        self.assertFalse(decision.proceed)
        self.assertIn("上限", decision.reason)

    # {
    #   "責務": {"test_decide_stops_when_teachers_are_short": "教師件数が最小件数に満たなければ、上限前でも止まることを確認する"},
    #   "処理": ["件数 4 の記録を最小件数 5 の方針で判定し、止まることを見る"],
    #   "副作用": {}
    # }
    def test_decide_stops_when_teachers_are_short(self) -> None:
        record = exit_cycle.ExItGenerationRecord(0, "full", "raw", 4, 0, 0.0)
        policy = exit_cycle.ExItCyclePolicy(max_generations=3, min_teacher_count=5)
        decision = exit_cycle.decide_next_generation(record, policy)
        self.assertFalse(decision.proceed)
        self.assertIn("最小件数", decision.reason)

    # {
    #   "責務": {"test_decide_rejects_wrong_types": "記録や方針の型が違う場合に TypeError を出すことを確認する"},
    #   "処理": ["型の違う引数を渡し、TypeError を確認する"],
    #   "副作用": {}
    # }
    def test_decide_rejects_wrong_types(self) -> None:
        with self.assertRaises(TypeError):
            exit_cycle.decide_next_generation(None, exit_cycle.ExItCyclePolicy())


if __name__ == "__main__":
    unittest.main()
